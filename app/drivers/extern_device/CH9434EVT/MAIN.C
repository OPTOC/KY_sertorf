/********************************** (C) COPYRIGHT *******************************
* File Name          : main.c
* Author             : WCH
* Version            : V1.0.0
* Date               : 2019/10/15
* Description        : Main program body.
*******************************************************************************/ 
#include "debug.h"
#include "HAL.H"
#include "CH376INC.h"
#include "send.h"
#include "CH9434.h"

#define		LONG_NAME_BUF_LEN	( LONG_NAME_PER_DIR * 20 )

UINT8		LongNameBuf[ LONG_NAME_BUF_LEN ];	/* ��ų��ļ��� */
UINT8		buf1[64];
UINT8		buf2[64];
UINT8		buf3[256];




u8 flag=0;






void TIM3_Int_Init(u16 arr,u16 psc)
{
    TIM_TimeBaseInitTypeDef  TIM_TimeBaseStructure;
	NVIC_InitTypeDef NVIC_InitStructure;

	RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE); //ʱ��ʹ��
	
	//��ʱ��TIM3��ʼ��
	TIM_TimeBaseStructure.TIM_Period = arr; //��������һ�������¼�װ�����Զ���װ�ؼĴ������ڵ�ֵ	
	TIM_TimeBaseStructure.TIM_Prescaler =psc; //����������ΪTIMxʱ��Ƶ�ʳ�����Ԥ��Ƶֵ
	TIM_TimeBaseStructure.TIM_ClockDivision = TIM_CKD_DIV1; //����ʱ�ӷָ�:TDTS = Tck_tim
	TIM_TimeBaseStructure.TIM_CounterMode = TIM_CounterMode_Up;  //TIM���ϼ���ģʽ
	TIM_TimeBaseInit(TIM3, &TIM_TimeBaseStructure); //����ָ���Ĳ�����ʼ��TIMx��ʱ�������λ
 
	TIM_ITConfig(TIM3,TIM_IT_Update,ENABLE ); //ʹ��ָ����TIM3�ж�,���������ж�

	//�ж����ȼ�NVIC����
	NVIC_InitStructure.NVIC_IRQChannel = TIM3_IRQn;  //TIM3�ж�
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 0;  //��ռ���ȼ�0��
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 3;  //�����ȼ�3��
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE; //IRQͨ����ʹ��
	NVIC_Init(&NVIC_InitStructure);  //��ʼ��NVIC�Ĵ���


	TIM_Cmd(TIM3, ENABLE);  //ʹ��TIMx					 
}




























void CH9434_US_DELAY(void)
{
	Delay_us(1);
}
/**************************************************************************************************
** ��������: GPIO_Toggle_INIT
** ��������: �ж���������
** �䡡  ��: ��
** �䡡  ��: ��
*******************************************************************************************************/
void GPIO_Toggle_INIT(void)
{
  GPIO_InitTypeDef  GPIO_InitStructure;
	
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB,ENABLE);	    
  GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;              
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;           
  GPIO_InitStructure.GPIO_Speed=GPIO_Speed_50MHz;
  GPIO_Init(GPIOB, &GPIO_InitStructure);                  
}

/*******************************************************************************
* Function Name  : main
* Description    : Main program.
* Input          : None
* Return         : None
*******************************************************************************/
int main(void)
{
	UINT8	s,i;
	UINT8 uart_iir = 0;
	UINT8 uart_lsr = 0;
	UINT8 uart_msr = 0;
	UINT8 uart_rec_buf = 0;
	UINT16	j,len;
	UINT16	*p;
	UINT32  bsize,test_bps;
	UINT8 mi;
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    Delay_Init();
	USART_Printf_Init(115200);
    printf("SystemClk:%d\r\n",SystemCoreClock);
	printf("CH376 TEST\r\n");
	GPIO_Toggle_INIT();                                  //INT���ų�ʼ��
    CH376T_SPIConfiguration();                           //SPI���ų�ʼ��
	TIM3_Int_Init(4999,7199);//10Khz�ļ���Ƶ�ʣ�������5000Ϊ500ms  
	Delay_Ms( 100 );  /* ��ʱ100���� */
	printf( "Start\n" );
	

	/*CH9434�ⲿ/�ڲ�ʱ�ӳ�ʼ��������ʼ����Ĭ��ʹ���ڲ�ʱ��*/
	CH9434InitClkMode(CH9434_ENABLE, CH9434_ENABLE, 13);
	Delay_ms(50);
	
	/*CH9434���ڳ�ʼ��*/
	test_bps = 115200;

	/*��ʼ������0*/
	//���ô���ͨ��ģʽ
	CH9434UARTxParaSet(CH9434_UART_IDX_0,						//����ѡ�� 
										test_bps, 										//����������
										CH9434_UART_8_BITS_PER_CHAR, 	//����λ����
										CH9434_UART_ONE_STOP_BIT, 		//ֹͣλ����
										CH9434_UART_NO_PARITY);				//��żУ��
	//���ô���FIFO
	CH9434UARTxFIFOSet(CH9434_UART_IDX_0,						//����ѡ�� 
										CH9434_ENABLE, 								//FIFO����ʹ��
										CH9434_UART_FIFO_MODE_256);		//FIFO�����ȼ�
	//��������
//	CH9434UARTxFlowSet(CH9434_UART_IDX_0, ENABLE);	//����ѡ������ʹ��
	//���ô����ж�
	CH9434UARTxIrqSet(CH9434_UART_IDX_0, 						//����ѡ��
										CH9434_DISABLE, 								//MODEM�ź��ж�
										CH9434_ENABLE, 								//��·״̬�ж�
										CH9434_DISABLE, 								//�����ж�
										CH9434_ENABLE);								//�����ж�
	//�жϿ���
	CH9434UARTxIrqOpen(CH9434_UART_IDX_0);					//����ѡ��
	//���ô���RTS��DTR����
	CH9434UARTxRtsDtrPin(CH9434_UART_IDX_0, CH9434_ENABLE, CH9434_ENABLE);//RTS���ŵ�ƽ״̬��DTR���ŵ�ƽ״̬

	/*��ʼ������1*/
	//���ô���ͨ��ģʽ
	CH9434UARTxParaSet(CH9434_UART_IDX_1,						//����ѡ�� 
										test_bps, 										//����������
										CH9434_UART_8_BITS_PER_CHAR, 	//����λ����
										CH9434_UART_ONE_STOP_BIT, 		//ֹͣλ����
										CH9434_UART_NO_PARITY);				//�Ƿ���żУ��
	//���ô���FIFO
	CH9434UARTxFIFOSet(CH9434_UART_IDX_1,						//����ѡ�� 
										CH9434_ENABLE, 								//FIFO����ʹ��
										CH9434_UART_FIFO_MODE_256);		//FIFO�����ȼ�
	//��������
	CH9434UARTxFlowSet(CH9434_UART_IDX_1, CH9434_DISABLE);	//����ѡ������ʹ��
//	//���ô����ж�
	CH9434UARTxIrqSet(CH9434_UART_IDX_1, 						//����ѡ��
										CH9434_DISABLE, 								//MODEM�ź��ж�
										CH9434_ENABLE, 								//��·״̬�ж�
										CH9434_DISABLE, 								//�����ж�
										CH9434_ENABLE);								//�����ж�
	//�жϿ���
	CH9434UARTxIrqOpen(CH9434_UART_IDX_1);					//����ѡ��
//	//���ô���RTS��DTR����
	CH9434UARTxRtsDtrPin(CH9434_UART_IDX_1, CH9434_ENABLE, CH9434_ENABLE);//RTS���ŵ�ƽ״̬��DTR���ŵ�ƽ״̬

	/*��ʼ������2*/
	//���ô���ͨ��ģʽ
	CH9434UARTxParaSet(CH9434_UART_IDX_2,						//����ѡ�� 
										test_bps, 										//����������
										CH9434_UART_8_BITS_PER_CHAR, 	//����λ����
										CH9434_UART_ONE_STOP_BIT, 		//ֹͣλ����
										CH9434_UART_NO_PARITY);				//�Ƿ���żУ��
	//���ô���FIFO
	CH9434UARTxFIFOSet(CH9434_UART_IDX_2,						//����ѡ�� 
										CH9434_ENABLE, 								//FIFO����ʹ��
										CH9434_UART_FIFO_MODE_256);		//FIFO�����ȼ�
	//��������
//	CH9434UARTxFlowSet(CH9434_UART_IDX_2, ENABLE);	//����ѡ������ʹ��
//	//���ô����ж�
//	CH9434UARTxIrqSet(CH9434_UART_IDX_2, 						//����ѡ��
//										CH9434_DISABLE, 								//MODEM�ź��ж�
//										CH9434_ENABLE, 								//��·״̬�ж�
//										CH9434_DISABLE, 								//�����ж�
//										CH9434_ENABLE);								//�����ж�
////	//�жϿ���
//	CH9434UARTxIrqOpen(CH9434_UART_IDX_2);					//����ѡ��
	//���ô���RTS��DTR����
//	CH9434UARTxRtsDtrPin(CH9434_UART_IDX_2, CH9434_ENABLE, CH9434_ENABLE);//RTS���ŵ�ƽ״̬��DTR���ŵ�ƽ״̬
										
	/*��ʼ������3*/
	//���ô���ͨ��ģʽ
	CH9434UARTxParaSet(CH9434_UART_IDX_3,						//����ѡ�� 
										test_bps, 										//����������
										CH9434_UART_8_BITS_PER_CHAR, 	//����λ����
										CH9434_UART_ONE_STOP_BIT, 		//ֹͣλ����
										CH9434_UART_NO_PARITY);				//�Ƿ���żУ��
	//���ô���FIFO
	CH9434UARTxFIFOSet(CH9434_UART_IDX_3,						//����ѡ�� 
										CH9434_ENABLE, 								//FIFO����ʹ��
										CH9434_UART_FIFO_MODE_256);		//FIFO�����ȼ�
	//��������
//	CH9434UARTxFlowSet(CH9434_UART_IDX_3, ENABLE);	//����ѡ������ʹ��
//	//���ô����ж�
//	CH9434UARTxIrqSet(CH9434_UART_IDX_3, 						//����ѡ��
//										CH9434_DISABLE, 								//MODEM�ź��ж�
//										CH9434_ENABLE, 								//��·״̬�ж�
//										CH9434_DISABLE, 								//�����ж�
//										CH9434_ENABLE);								//�����ж�
////	//�жϿ���
//	CH9434UARTxIrqOpen(CH9434_UART_IDX_3);					//����ѡ��
	//���ô���RTS��DTR����
//	CH9434UARTxRtsDtrPin(CH9434_UART_IDX_3, CH9434_ENABLE, CH9434_ENABLE);//RTS���ŵ�ƽ״̬��DTR���ŵ�ƽ״̬

    Delay_Ms( 1 );
	WriteCH438Data( CH9434_UARTx_SCR_ADD, 0xaa );
    s = ReadCH438Data( CH9434_UARTx_SCR_ADD );
    printf("1 %02X\n", s );
    WriteCH438Data( CH9434_UARTx_SCR_ADD, 0x55 );
		s = ReadCH438Data( CH9434_UARTx_SCR_ADD );
    printf("2 %02X\n", s );
		s = ReadCH438Data( CH9434_CLK_CTRL_CFG_ADD );
		printf("CH9434_CLK_CTRL_CFG_ADD: %02X\r\n", s );
		
		
		
/* ������·��ʼ�� */

    WriteCH438Data( CH9434_UARTx_IER_ADD, 0x0d );
	WriteCH438Data( CH9434_UARTx_LCR_ADD, 0x03 );


    

	CH9434UARTxTest(0);  //ö�����мĴ�����ֵ
	
    CH9434UARTxSetTxFIFOData(0, "uart0", 6);
		
		/*     IO  */
	for(mi=0; mi<25; ++mi)
	{
		CH9434GPIOFuncSet(CH9434_GPIO_0+mi, CH9434_GPIO_ENABLE, CH9434_GPIO_DIR_OUT, CH9434_GPIO_PU_DISABLE, CH9434_GPIO_PD_DISABLE);
	}
	for(mi=0; mi<25; ++mi)
	{
		CH9434GPIOPinOut(CH9434_GPIO_0+mi,CH9434_GPIO_SET);
	}
	CH9434GPIOFuncSet(CH9434_GPIO_1, CH9434_GPIO_DISABLE, CH9434_GPIO_DIR_OUT, CH9434_GPIO_PU_DISABLE, CH9434_GPIO_PD_DISABLE);
	CH9434UARTxTnowSet(CH9434_UART_IDX_0, 1, 0);
	 Delay_Ms(10);
	while(1)
	{
		if(GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_10) == 0) //INT��ƽΪ��
		{
			uart_iir = CH9434UARTxReadIIR(CH9434_UART_IDX_0);
//				printf("uart_iir:%02x\r\n",uart_iir);
			switch(uart_iir & 0x0f)
			{
				case 0x01://û���ж�
					break;
				
				case 0x06://������·״̬
					uart_lsr = CH9434UARTxReadLSR(CH9434_UART_IDX_0);
	//						dg_log("uart_lsr:%02x\r\n",uart_lsr);
					while((uart_lsr & 0x01) == 0x01)
					{
						CH9434UARTxGetRxFIFOData(CH9434_UART_IDX_0,&uart_rec_buf,1);
						USART_SendData(USART1, (u16_t)uart_rec_buf);
						uart_lsr = CH9434UARTxReadLSR(CH9434_UART_IDX_0);
					}
					break;
					
				case 0x04://�������ݿ���	
					uart_lsr = CH9434UARTxReadLSR(CH9434_UART_IDX_0);
	//						dg_log("uart_lsr:%02x\r\n",uart_lsr);
					while((uart_lsr & 0x01) == 0x01)
					{
						CH9434UARTxGetRxFIFOData(CH9434_UART_IDX_0,buf3,1);
//						printf("%c", buf3[0] );//��ӡ��ȡ������
//						USART_SendData(USART1, (u16_t)uart_rec_buf);
						uart_lsr = CH9434UARTxReadLSR(CH9434_UART_IDX_0);
					}	
					break;
					
				case 0x0C://�������ݳ�ʱ
					
					uart_lsr = CH9434UARTxReadLSR(CH9434_UART_IDX_0);
//				    printf("uart_lsr:%02x\r\n",uart_lsr);
				
				    len = CH9434UARTxGetTxFIFOLen(CH9434_UART_IDX_0);
//				    printf("len:%x\r\n",len);
	//						dg_log("uart_lsr:%02x\r\n",uart_lsr);
					while((uart_lsr & 0x01) == 0x01)
					{
						CH9434UARTxGetRxFIFOData(CH9434_UART_IDX_0,buf3,1);
//						for(i=0;i<len;i++)
//						printf("%c", buf3[0] );//��ӡ��ȡ������
//						USART_SendData(USART1, (u16_t)uart_rec_buf);
						CH9434UARTxSetTxFIFOData(CH9434_UART_IDX_0, buf3, 1);
						uart_lsr = CH9434UARTxReadLSR(CH9434_UART_IDX_0);
					}	
					break;
					
				case 0x02://THR�Ĵ�����
					break;
				
				case 0x00://modem�źű仯
					uart_msr = CH9434UARTxReadMSR(CH9434_UART_IDX_0);
	//						dg_log("uart_msr:%02x\r\n",uart_msr);
					break;
			}
		}
	}
}


//��ʱ��3�жϷ������
void TIM3_IRQHandler(void)   //TIM3�ж�
{
	u8 mj;
	if (TIM_GetITStatus(TIM3, TIM_IT_Update) != RESET)  //���TIM3�����жϷ������
	{
		TIM_ClearITPendingBit(TIM3, TIM_IT_Update  );  //���TIMx�����жϱ�־ 
		
		if(flag%2==0)
		{
				CH9434GPIOPinOut(CH9434_GPIO_0,CH9434_GPIO_SET);
				CH9434GPIOPinOut(CH9434_GPIO_1,CH9434_GPIO_SET);
				for(mj=0; mj<23; ++mj)
				{
					CH9434GPIOPinOut(CH9434_GPIO_2+mj,CH9434_GPIO_SET);
				}
		}
		else
		{
				CH9434GPIOPinOut(CH9434_GPIO_0,CH9434_GPIO_RESET);
				CH9434GPIOPinOut(CH9434_GPIO_1,CH9434_GPIO_RESET);
				for(mj=0; mj<23; ++mj)
				{
					CH9434GPIOPinOut(CH9434_GPIO_2+mj,CH9434_GPIO_RESET);
				}
		}
		flag++;
		if(flag==10)
		{
			flag=0;
		}
		
	}
}

