/*
 * can.c
 *  Created on: 2026��6��9��
 *      Author: ������
 */
#include "Cpu.h"
#include "can.h"  // �������ͷ�ļ�

can_message_t recvMsg_CAN0;
can_message_t recvMsg_CAN1;

// �޸�����.h����һ�� volatile uint8_t
volatile uint8_t IRQ_CAN0_RX;
volatile uint8_t IRQ_CAN1_RX;

#define Rx_Filter  0x0

#define RX_MAILBOX_CAN0  (0UL)
#define TX_MAILBOX_CAN0  (1UL)

#define RX_MAILBOX_CAN1  (2UL)
#define TX_MAILBOX_CAN1  (3UL)

/*�˽ṹ���������Ϊȫ�ֱ��� �����ͱ���Ϊң��֡*/
can_buff_config_t Rx_buffCfg =  {
    .enableFD = false, // classic CAN֡
    .enableBRS = false, //�ɱ䲨����
    .fdPadding = 0U,
    .idType = CAN_MSG_ID_STD, //��׼֡
    .isRemote = false
};

can_buff_config_t Tx_buffCfg =  {
    .enableFD = false,
    .enableBRS = false,
    .fdPadding = 0U,
    .idType = CAN_MSG_ID_STD,
    .isRemote = false
};

void CAN0_Callback_Func (uint32_t instance,can_event_t event,uint32_t buffIdx,void *flexcanState)
  {
	(void)flexcanState;//�˴���ֹ����
	(void)instance;
	(void)buffIdx;
	CAN_Receive(&can_pal0_instance, RX_MAILBOX_CAN0, &recvMsg_CAN0); //���ձ��Ĳ�����ע��ص�����
	switch(event)//�ص��¼�
		{
			case CAN_EVENT_RX_COMPLETE: //������� �¼�
				IRQ_CAN0_RX =1;
				break;
			case CAN_EVENT_TX_COMPLETE: //��������¼�
				break;
			default:
				break;
		}
  }

void CAN1_Callback_Func (uint32_t instance,can_event_t event,uint32_t buffIdx,void *flexcanState)
  {
	(void)flexcanState;
	(void)instance;
	(void)buffIdx;
	CAN_Receive(&can_pal1_instance, RX_MAILBOX_CAN1, &recvMsg_CAN1);
	switch(event)
		{
		case CAN_EVENT_RX_COMPLETE:
			IRQ_CAN1_RX =1;
			break;
		case CAN_EVENT_TX_COMPLETE:
			break;
		default:
			break;
		}
  }

void CAN0_Init(void)
{
	  CAN_Init(&can_pal0_instance, &can_pal0_Config0);
	  CAN_ConfigRxBuff(&can_pal0_instance, RX_MAILBOX_CAN0, &Rx_buffCfg, Rx_Filter); //ע��������ú�MSGID������(�����������Ϊ0x1����ֻ����msgid 0x1�����ı���)
	  CAN_ConfigTxBuff(&can_pal0_instance, TX_MAILBOX_CAN0, &Tx_buffCfg); //���÷���
	  /*����MSGID�����룬������Կ�������Ϊ��11bit MSGID��ַ�Ĺ���
	  ���ĳbitλ��Ҫ��������Ϊ1,����������Ϊ0,������������Ϊ0x7ff�����ȫ����׼id,�������Ϊ0x7fe,��ֻ�ܽ���0x01�ı���(������0x0�ĵ�ַ)*/
	  CAN_SetRxFilter(&can_pal0_instance,CAN_MSG_ID_STD,RX_MAILBOX_CAN0,0); //����MSGID���룬
	  CAN_InstallEventCallback(&can_pal0_instance,&CAN0_Callback_Func,(void*)0); //ע��ص�����
	  CAN_Receive(&can_pal0_instance, RX_MAILBOX_CAN0, &recvMsg_CAN0); //*****�ص�****�˺�����ֻ�н������� ���������ص�����������.
}

void CAN1_Init(void)
{
	  CAN_Init(&can_pal1_instance, &can_pal1_Config0);
	  CAN_ConfigRxBuff(&can_pal1_instance, RX_MAILBOX_CAN1, &Rx_buffCfg, Rx_Filter);
	  CAN_ConfigTxBuff(&can_pal1_instance, TX_MAILBOX_CAN1, &Tx_buffCfg);
	  CAN_SetRxFilter(&can_pal1_instance,CAN_MSG_ID_STD,RX_MAILBOX_CAN1,0);
	  CAN_InstallEventCallback(&can_pal1_instance,&CAN1_Callback_Func,(void*)0);
	  CAN_Receive(&can_pal1_instance, RX_MAILBOX_CAN1, &recvMsg_CAN1);
}




