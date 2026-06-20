#!/usr/bin/env python3
"""
SmartGate UDS Monitor - Real-time UDS response decoder
Monitors serial port, parses CAN1_RX UDS responses, displays formatted output.
"""
import serial
import sys
import time
from datetime import datetime

# ================================================================
# UDS Service Names & Decoders
# ================================================================
UDS_SID_NAMES = {
    0x10: "DiagnosticSessionControl",
    0x11: "ECUReset",
    0x14: "ClearDiagnosticInformation",
    0x19: "ReadDTCInformation",
    0x22: "ReadDataByIdentifier",
    0x27: "SecurityAccess",
    0x28: "CommunicationControl",
    0x2E: "WriteDataByIdentifier",
    0x31: "RoutineControl",
    0x34: "RequestDownload",
    0x36: "TransferData",
    0x37: "RequestTransferExit",
    0x3E: "TesterPresent",
    0x85: "ControlDTCSetting",
}

SESSION_NAMES = {0x01: "Default", 0x02: "Programming", 0x03: "Extended"}

NRC_NAMES = {
    0x10: "GeneralReject", 0x11: "ServiceNotSupported",
    0x12: "SubFunctionNotSupported", 0x13: "IncorrectMessageLength",
    0x22: "ConditionsNotCorrect", 0x24: "RequestSequenceError",
    0x31: "RequestOutOfRange", 0x33: "SecurityAccessDenied",
    0x35: "InvalidKey", 0x70: "UploadDownloadNotAccepted",
    0x73: "WrongBlockSeqCounter", 0x78: "ResponsePending",
}

DID_NAMES = {
    0x1001: "System Voltage (mV)",
    0x1002: "MCU Temperature (C)",
    0x1003: "Firmware Version",
    0x1004: "CAN Bus Status",
    0x1005: "Active Session",
    0x1006: "Security Level",
    0x1200: "BMS SOC (%)",
    0x1201: "BMS Pack Voltage (mV)",
    0xF180: "Boot Count",
    0xF200: "Flash CRC32",
}

class UDSDecoder:
    @staticmethod
    def decode(data):
        """Decode UDS response byte array into human-readable format."""
        if len(data) < 2:
            return f"Raw: {' '.join(f'{b:02X}' for b in data)}"

        pci = data[0]
        pci_type = pci & 0xF0
        payload = data[1:] if pci_type == 0x00 else None  # SF

        if payload is None or len(payload) < 1:
            return f"Raw: {' '.join(f'{b:02X}' for b in data)}"

        sid = payload[0]
        # Negative response?
        if sid == 0x7F and len(payload) >= 3:
            req_sid = payload[1]
            nrc = payload[2]
            req_name = UDS_SID_NAMES.get(req_sid & 0x3F, f"0x{req_sid:02X}")
            nrc_name = NRC_NAMES.get(nrc, f"Unknown")
            return f"NEGATIVE: SID={req_name}, NRC=0x{nrc:02X} ({nrc_name})"

        # Positive response: SID + 0x40
        if sid >= 0x40:
            req_sid = sid - 0x40
            name = UDS_SID_NAMES.get(req_sid, f"0x{req_sid:02X}")
            resp_data = payload[1:]

            if req_sid == 0x10:  # Session Control
                if len(resp_data) >= 5:
                    sub = resp_data[0]
                    p2 = (resp_data[1]<<8) | resp_data[2]
                    p2s = (resp_data[3]<<8) | resp_data[4]
                    sname = SESSION_NAMES.get(sub, f"0x{sub:02X}")
                    return f"SessionControl: {sname} (P2={p2}ms, P2*={p2s}ms)"
            elif req_sid == 0x22:  # Read DID
                if len(resp_data) >= 2:
                    did = (resp_data[0]<<8) | resp_data[1]
                    did_name = DID_NAMES.get(did, f"0x{did:04X}")
                    val = resp_data[2:]
                    val_str = ' '.join(f'{b:02X}' for b in val)
                    val_int = int.from_bytes(val, 'big') if len(val) <= 4 else 0
                    return f"ReadDID {did_name} = {val_str} ({val_int})"
            elif req_sid == 0x27:  # Security Access
                sub = resp_data[0] if len(resp_data) >= 1 else 0
                if sub in [0x01, 0x03, 0x05]:
                    seed = ' '.join(f'{b:02X}' for b in resp_data[1:])
                    return f"SecurityAccess: Seed = {seed}"
                elif sub in [0x02, 0x04, 0x06]:
                    return f"SecurityAccess: Key Accepted (Unlocked)"
            elif req_sid == 0x19:  # Read DTC
                if len(resp_data) >= 3:
                    dtc_cnt = resp_data[2]
                    return f"ReadDTC: {dtc_cnt} confirmed DTC(s)"
            elif req_sid == 0x34:  # Request Download
                if len(resp_data) >= 2:
                    blk = (resp_data[0]<<8) | resp_data[1]
                    return f"RequestDownload: MaxBlockSize={blk} bytes"
            elif req_sid == 0x36:  # Transfer Data
                blk = resp_data[0] if len(resp_data) >= 1 else 0
                return f"TransferData: Block #{blk} OK"
            elif req_sid == 0x37:  # Transfer Exit
                if len(resp_data) >= 4:
                    crc = (resp_data[0]<<24)|(resp_data[1]<<16)|(resp_data[2]<<8)|resp_data[3]
                    return f"TransferExit: CRC32=0x{crc:08X}"
                return "TransferExit: OK"
            elif req_sid == 0x3E:  # Tester Present
                return "TesterPresent: ACK"
            elif req_sid == 0x31:  # Routine Control
                return f"RoutineControl: { ' '.join(f'{b:02X}' for b in resp_data) }"
            elif req_sid == 0x14:  # Clear DTC
                return "ClearDTC: Done"
            elif req_sid == 0x2E:  # Write DID
                return "WriteDID: Done"
            elif req_sid == 0x28:  # Comm Control
                return "CommunicationControl: Done"
            elif req_sid == 0x85:  # Control DTC Setting
                sub = resp_data[0] if len(resp_data) >= 1 else 0
                state = "ON" if sub == 0x01 else "OFF"
                return f"ControlDTCSetting: DTC {state}"
            elif req_sid == 0x11:  # ECU Reset
                return "ECUReset: Executing..."

            return f"{name}: {' '.join(f'{b:02X}' for b in resp_data)}"
        return f"Unknown: {' '.join(f'{b:02X}' for b in data)}"


class SmartGateMonitor:
    """Reads serial from SmartGate board, parses UDS CAN bus traffic."""

    COLOR_RESET = "\033[0m"
    COLOR_GREEN = "\033[92m"
    COLOR_YELLOW = "\033[93m"
    COLOR_CYAN = "\033[96m"
    COLOR_RED = "\033[91m"
    COLOR_BOLD = "\033[1m"

    def __init__(self, port="COM7", baud=115200):
        self.port = port
        self.baud = baud
        self.ser = None
        self.rx_count = 0
        self.last_test = ""

    def open(self):
        try:
            import serial as ser_mod
            self.ser = ser_mod.Serial(self.port, self.baud, timeout=0.1)
            print(f"{self.COLOR_GREEN}Connected to {self.port} @ {self.baud}{self.COLOR_RESET}")
            return True
        except Exception as e:
            print(f"{self.COLOR_RED}Failed to open {self.port}: {e}{self.COLOR_RESET}")
            print(f"Available ports:")
            from serial.tools.list_ports import comports
            for p in comports():
                print(f"  {p.device} - {p.description}")
            return False

    def parse_line(self, line):
        """Parse a single line of serial output."""
        line = line.strip()
        if not line:
            return

        # Detect test headers
        if line.startswith("=== ["):
            self.last_test = line
            print(f"\n{self.COLOR_BOLD}{self.COLOR_CYAN}{line}{self.COLOR_RESET}")
            return

        # Detect CAN RX on CAN1 (UDS response with DATA)
        if "CAN1_RX: ID=0x7E8" in line:
            self.rx_count += 1
            ts = datetime.now().strftime("%H:%M:%S")
            # Parse DATA=... field
            if "DATA=" in line:
                hex_str = line.split("DATA=")[1].strip()
                try:
                    data = bytes.fromhex(hex_str)
                    decoded = UDSDecoder.decode(data)
                    print(f"  {self.COLOR_GREEN}[{ts}] {decoded}{self.COLOR_RESET}")
                    return
                except:
                    pass
            print(f"  {self.COLOR_GREEN}[{ts}] UDS Response{self.COLOR_RESET}")
            return

        # Detect CAN RX debug (request received)
        if "CAN0_RX: ID=0x7E0" in line:
            parts = line.split()
            for p in parts:
                if p.startswith("LEN="):
                    print(f"  {self.COLOR_YELLOW}-> UDS Request received (LEN={p[4:]}){self.COLOR_RESET}")

        # UDS processing
        if "UDS processing" in line:
            return  # already handled

        # Other debug
        if line.startswith("CAN"):
            # Don't print periodic CAN traffic unless it's diagnostic
            if "0x123" not in line and "0x124" not in line:
                print(f"  {line}")

    def run(self):
        """Main loop: read serial and display."""
        if not self.open():
            return

        print(f"{self.COLOR_CYAN}{'='*60}{self.COLOR_RESET}")
        print(f"{self.COLOR_BOLD}SmartGate UDS Monitor - Press BTN2 on board to test{self.COLOR_RESET}")
        print(f"{self.COLOR_CYAN}{'='*60}{self.COLOR_RESET}")
        print()

        line_buf = ""
        try:
            while True:
                if self.ser.in_waiting:
                    ch = self.ser.read().decode('ascii', errors='ignore')
                    if ch == '\r':
                        self.parse_line(line_buf)
                        line_buf = ""
                    elif ch == '\n':
                        pass
                    else:
                        line_buf += ch
                else:
                    time.sleep(0.01)
        except KeyboardInterrupt:
            print(f"\n{self.COLOR_GREEN}Monitor stopped. {self.rx_count} UDS responses received.{self.COLOR_RESET}")
        finally:
            self.ser.close()


if __name__ == "__main__":
    port = sys.argv[1] if len(sys.argv) > 1 else "COM7"
    baud = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
    monitor = SmartGateMonitor(port, baud)
    monitor.run()
