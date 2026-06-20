/*
 * SmartGate - S32K148 UDS/CAN Gateway
 */

#include "Cpu.h"
#include "uart.h"
#include "key.h"
#include "FreeRTOS.h"
#include "task.h"
#include "can.h"

#include "Bsw/CanIf.h"
#include "Bsw/CanTp.h"
#include "Bsw/PduR.h"
#include "Bsw/Dcm.h"
#include "Bsw/Dem.h"

#define CANIF_TASK_PRIORITY          (10U)
#define CANTP_TASK_PRIORITY          (9U)
#define DCM_TASK_PRIORITY            (8U)
#define DEM_TASK_PRIORITY            (6U)
#define APP_TASK_PRIORITY            (5U)
#define MAIN_TASK_PRIORITY           (4U)
#define LED_TASK_PRIORITY            (1U)

#define LED_STACK_SIZE               configMINIMAL_STACK_SIZE
#define BSW_STACK_SIZE               (512U)
#define APP_STACK_SIZE               (256U)
#define MAIN_STACK_SIZE              configMINIMAL_STACK_SIZE

#define CANIF_TASK_PERIOD_MS         (1U)
#define CANTP_TASK_PERIOD_MS         (5U)
#define DCM_TASK_PERIOD_MS           (10U)
#define DEM_TASK_PERIOD_MS           (50U)
#define APP_TASK_PERIOD_MS           (100U)
#define MAIN_TASK_PERIOD_MS          (20U)
#define LED_TOGGLE_MS                (500U)

#define LED1_PIN                     (23U)
#define LED_GPIO_GROUP               PTE
#define LED1_TOGGLE()                PINS_DRV_TogglePins(LED_GPIO_GROUP, (1U << LED1_PIN))

volatile int exit_code = 0;
#define PEX_RTOS_START               rtos_start

void BswCanIf_Task(void *pvParameters);
void BswCanTp_Task(void *pvParameters);
void BswDcm_Task(void *pvParameters);
void BswDem_Task(void *pvParameters);
void App_Task(void *pvParameters);
void Main_Task(void *pvParameters);
void Led_Task(void *pvParameters);
void rtos_start(void);

static void Hardware_Init(void)
{
    CLOCK_SYS_Init(g_clockManConfigsArr, CLOCK_MANAGER_CONFIG_CNT,
                   g_clockManCallbacksArr, CLOCK_MANAGER_CALLBACK_CNT);
    CLOCK_SYS_UpdateConfiguration(0U, CLOCK_MANAGER_POLICY_AGREEMENT);
    PINS_DRV_Init(NUM_OF_CONFIGURED_PINS, g_pin_mux_InitConfigArr);
    LPUART_DRV_Init(INST_LPUART1, &lpuart1_State, &lpuart1_InitConfig0);
    CAN0_Init();
    CAN1_Init();
}

static void Bsw_Init(void)
{
    u1_printf("SmartGate BSW init...\r\n");
    u1_printf("  [1/5] CanIf..."); CanIf_Init(); u1_printf("OK\r\n");
    u1_printf("  [2/5] CanTp..."); CanTp_Init(); u1_printf("OK\r\n");
    u1_printf("  [3/5] PduR...");  PduR_Init();  u1_printf("OK\r\n");
    u1_printf("  [4/5] Dcm...");   Dcm_Init();   u1_printf("OK\r\n");
    u1_printf("  [5/5] Dem...");   Dem_Init();   u1_printf("OK\r\n");
    u1_printf("BSW stack ready!\r\n");
}

void BswCanIf_Task(void *pvParameters)
{ (void)pvParameters; while(1) { CanIf_MainFunction(); vTaskDelay(CANIF_TASK_PERIOD_MS); } }

void BswCanTp_Task(void *pvParameters)
{ (void)pvParameters; while(1) { CanTp_MainFunction(); vTaskDelay(CANTP_TASK_PERIOD_MS); } }

void BswDcm_Task(void *pvParameters)
{ (void)pvParameters; while(1) { Dcm_MainFunction(); vTaskDelay(DCM_TASK_PERIOD_MS); } }

void BswDem_Task(void *pvParameters)
{ (void)pvParameters; while(1) { Dem_MainFunction(); vTaskDelay(DEM_TASK_PERIOD_MS); } }

void App_Task(void *pvParameters)
{
    (void)pvParameters;
    static uint32 cycle = 0;
    while(1) {
        cycle++;
        if (cycle % 50U == 0U)  Dem_SetEventStatus(0x0001U, 1U);
        if (cycle % 53U == 0U)  Dem_SetEventStatus(0x0001U, 0U);
        if (cycle % 100U == 0U) Dem_SetEventStatus(0x0003U, 1U);
        if (cycle % 103U == 0U) Dem_SetEventStatus(0x0003U, 0U);
        vTaskDelay(APP_TASK_PERIOD_MS);
    }
}

void Main_Task(void *pvParameters)
{
    (void)pvParameters;
    static uint8_t testId = 0U;
    while(1) {
        uint32_t ps = KEY_Proc(0);
        if (ps == BTN2_PRES) {
            can_message_t m = {.cs=0,.id=0x7E0,.length=0};
            uint8_t *d = m.data;
            switch (testId) {
            case 0: d[0]=0x02;d[1]=0x10;d[2]=0x02;m.length=3; u1_printf("=== [%d] 10 02 ProgramSession ===\r\n",testId); break;
            case 1: d[0]=0x02;d[1]=0x27;d[2]=0x01;m.length=3; u1_printf("=== [%d] 27 01 RequestSeed ===\r\n",testId); break;
            case 2: d[0]=0x06;d[1]=0x27;d[2]=0x02;d[3]=0xED;d[4]=0xCB;d[5]=0xA9;d[6]=0x87;m.length=7; u1_printf("=== [%d] 27 02 SendKey ===\r\n",testId); break;
            case 3: d[0]=0x02;d[1]=0x3E;d[2]=0x00;m.length=3; u1_printf("=== [%d] 3E TesterPresent ===\r\n",testId); break;
            case 4: d[0]=0x05;d[1]=0x34;d[2]=0x00;d[3]=0x11;d[4]=0x10;d[5]=0x02;m.length=6; u1_printf("=== [%d] 34 ReqDownload ===\r\n",testId); break;
            case 5: d[0]=0x04;d[1]=0x36;d[2]=0x01;d[3]=0xAA;d[4]=0xBB;m.length=5; u1_printf("=== [%d] 36 TransferData ===\r\n",testId); break;
            case 6: d[0]=0x01;d[1]=0x37;m.length=2; u1_printf("=== [%d] 37 TransferExit ===\r\n",testId); break;
            case 7: d[0]=0x03;d[1]=0x22;d[2]=0xF2;d[3]=0x00;m.length=4; u1_printf("=== [%d] 22 F200 ReadCRC ===\r\n",testId); break;
            case 8: d[0]=0x02;d[1]=0x10;d[2]=0x03;m.length=3; u1_printf("=== [%d] 10 03 ExtendedSession ===\r\n",testId); break;
            case 9: d[0]=0x03;d[1]=0x22;d[2]=0x10;d[3]=0x01;m.length=4; u1_printf("=== [%d] 22 1001 ReadVoltage ===\r\n",testId); break;
            case 10:d[0]=0x03;d[1]=0x22;d[2]=0x12;d[3]=0x00;m.length=4; u1_printf("=== [%d] 22 1200 ReadSOC ===\r\n",testId); break;
            case 11:d[0]=0x03;d[1]=0x22;d[2]=0x10;d[3]=0x03;m.length=4; u1_printf("=== [%d] 22 1003 ReadFwVer ===\r\n",testId); break;
            }
            CAN_Send(&can_pal1_instance, TX_MAILBOX_CAN1, &m);
            testId = (testId + 1U) % 12U;
        }
        vTaskDelay(MAIN_TASK_PERIOD_MS);
    }
}

void Led_Task(void *pvParameters)
{ (void)pvParameters; while(1) { LED1_TOGGLE(); vTaskDelay(LED_TOGGLE_MS); } }

void rtos_start(void)
{
    xTaskCreate(BswCanIf_Task, "CanIf", BSW_STACK_SIZE, NULL, CANIF_TASK_PRIORITY, NULL);
    xTaskCreate(BswCanTp_Task, "CanTp", BSW_STACK_SIZE, NULL, CANTP_TASK_PRIORITY, NULL);
    xTaskCreate(BswDcm_Task,   "Dcm",   BSW_STACK_SIZE, NULL, DCM_TASK_PRIORITY,   NULL);
    xTaskCreate(BswDem_Task,   "Dem",   BSW_STACK_SIZE, NULL, DEM_TASK_PRIORITY,   NULL);
    xTaskCreate(App_Task,      "App",   APP_STACK_SIZE,  NULL, APP_TASK_PRIORITY,  NULL);
    xTaskCreate(Main_Task,     "Main",  MAIN_STACK_SIZE, NULL, MAIN_TASK_PRIORITY, NULL);
    xTaskCreate(Led_Task,      "LED",   LED_STACK_SIZE,  NULL, LED_TASK_PRIORITY,  NULL);
    u1_printf("All 7 tasks created, starting scheduler...\r\n");
    vTaskStartScheduler();
}

int main(void)
{
  #ifdef PEX_RTOS_INIT
    PEX_RTOS_INIT();
  #endif

    Hardware_Init();
    u1_printf("\r\n======= SmartGate S32K148 UDS/CAN Gateway =======\r\n");
    Bsw_Init();
    u1_printf("All systems ready. Press BTN2 to cycle UDS tests.\r\n");

  #ifdef PEX_RTOS_START
    PEX_RTOS_START();
  #endif

  for(;;) {
    if(exit_code != 0) break;
  }
  return exit_code;
}
