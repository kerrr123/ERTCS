#include "stm32f10x.h"
#include "user_usart.h"
#include "user_esp8266.h"

//串口1接收缓冲区：保存一帧JSON命令，收到'}'或换行后交给主循环处理
static volatile uint8_t RxLine[USART1_RX_BUF_SIZE + 1];
static volatile uint16_t RxIndex = 0;
static volatile uint8_t CmdReady = FALSE;
static uint8_t s_json_print_enabled = TRUE;

static uint8_t USART1_TextEquals(const char *a, const char *b)
{
  char ca;
  char cb;

  while((*a != '\0') && (*b != '\0'))
  {
    ca = *a;
    cb = *b;

    if((ca >= 'a') && (ca <= 'z'))
    {
      ca = (char)(ca - 32);
    }
    if((cb >= 'a') && (cb <= 'z'))
    {
      cb = (char)(cb - 32);
    }

    if(ca != cb)
    {
      return FALSE;
    }

    a++;
    b++;
  }

  return ((*a == '\0') && (*b == '\0')) ? TRUE : FALSE;
}

void USART1_SetJsonPrint(uint8_t enable)
{
  s_json_print_enabled = (enable != 0U) ? TRUE : FALSE;
}

uint8_t USART1_GetJsonPrint(void)
{
  return s_json_print_enabled;
}

/**************************************************************************************
 * Description: Handle local text commands sent from USART1.
 *              JS0/JS1: disable/enable local JSON printing.
 *              AT0/AT1: disable/enable local ESP8266 AT log printing.
 * Returns TRUE when the command was consumed.
 **************************************************************************************/
uint8_t USART1_HandleLocalCommand(const uint8_t *cmd)
{
  char token[8];
  uint8_t len = 0;
  const uint8_t *p = cmd;

  if(cmd == 0)
  {
    return FALSE;
  }

  while((*p != '\0') && (len < (uint8_t)(sizeof(token) - 1U)))
  {
    if((*p != ' ') && (*p != '\t') && (*p != '\r') && (*p != '\n'))
    {
      token[len++] = (char)(*p);
    }
    p++;
  }
  token[len] = '\0';

  if(USART1_TextEquals(token, "JS0") == TRUE)
  {
    USART1_SetJsonPrint(FALSE);
    USART1_SendDebugStr("[CFG] JSON print OFF\r\n");
    return TRUE;
  }

  if(USART1_TextEquals(token, "JS1") == TRUE)
  {
    USART1_SetJsonPrint(TRUE);
    USART1_SendDebugStr("[CFG] JSON print ON\r\n");
    return TRUE;
  }

  if(USART1_TextEquals(token, "AT0") == TRUE)
  {
    ESP8266_SetLogEnabled(FALSE);
    USART1_SendDebugStr("[CFG] AT log OFF\r\n");
    return TRUE;
  }

  if(USART1_TextEquals(token, "AT1") == TRUE)
  {
    ESP8266_SetLogEnabled(TRUE);
    USART1_SendDebugStr("[CFG] AT log ON\r\n");
    return TRUE;
  }

  return FALSE;
}

/**************************************************************************************
 * 描  述 : 初始化USART1并配置USART1中断优先级
 * 入  参 : 无
 * 返回值 : 无
 **************************************************************************************/
void USART1_Init(void)
{
	// 声明一张"空白表格"（局部变量，在栈上）
  	GPIO_InitTypeDef  		GPIO_InitStructure;
	USART_InitTypeDef		USART_InitStructure;
	USART_ClockInitTypeDef  USART_ClockInitStructure;
	NVIC_InitTypeDef		NVIC_InitStructure;

  	//打开所用GPIO及串口1的时钟
  	RCC_APB2PeriphClockCmd( RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1 , ENABLE); 
  
  	// 填表
  	//配置的IO是PA9，串口1的TXD
	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_9;                
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;           //推挽输出
	GPIO_Init(GPIOA, &GPIO_InitStructure);
  	//配置的IO是PA10，串口1的RXD
	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;     //浮空输入
	// 交表：库函数按表去写寄存器
	GPIO_Init(GPIOA, &GPIO_InitStructure);
	
  	//配置串口1的硬件参数
	USART_DeInit(USART1);                                            //将外设USART1寄存器重设为缺省值
	USART_InitStructure.USART_BaudRate = 19200;                      //设置串口1波特率为19200
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;      //设置一个帧中传输数据位 
	USART_InitStructure.USART_StopBits = USART_StopBits_1;           //定义发送的停止位数目为1
	USART_InitStructure.USART_Parity = USART_Parity_No;              //奇偶失能
	//要不要用 RTS/CTS 两根额外的信号线来“打招呼”	
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;     //硬件流控制失能
	//全双工
	USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;                     //发送接收使能
	USART_Init(USART1, &USART_InitStructure);    

	USART_ClockInitStructure.USART_Clock = USART_Clock_Disable;      //时钟低电平活动
	USART_ClockInitStructure.USART_CPOL = USART_CPOL_Low;            //设置SCLK引脚上时钟输出的极性为低电平
	USART_ClockInitStructure.USART_CPHA = USART_CPHA_1Edge;          //时钟第一个边沿进行数据捕获
	USART_ClockInitStructure.USART_LastBit = USART_LastBit_Disable;  //最后一位数据的时钟脉冲不从SCLK输出
	USART_ClockInit(USART1, &USART_ClockInitStructure); 
	
  	// 第 1 道门：端口收到字节(RXNE)就发中断请求
	USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);                   //使能USART1接收中断
	USART_Cmd(USART1, ENABLE);                                       //使能USART1外设
	
  	//配置串口1中断优先级
	NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);                  //NVIC_Group:先占优先级2位，从优先级2位
	// 走哪条通道
	NVIC_InitStructure.NVIC_IRQChannel = USART1_IRQn;	               //配置为串口1中断
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority=1;          //先占优先级为1
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = 3;	             //从优先级为3
	// 第 2 道门：NVIC的条件通道打开
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;                  //使能中断通道

	NVIC_Init(&NVIC_InitStructure);
}

/**************************************************************************************
 * 描  述 : USART1发送函数
 * 入  参 : 单个字符
 * 返回值 : 无
 **************************************************************************************/
void USART1_SendDebugByte(uint8_t byte)
{
	while(USART_GetFlagStatus(USART1,USART_FLAG_TC) != SET);// 等上一次发送完成
	USART_SendData(USART1, byte);                           // 只发给本地USART1
}

void USART1_SendByte(uint8_t byte)
{
  if(s_json_print_enabled != FALSE)
  {
    USART1_SendDebugByte(byte);
  }
  ESP8266_LinkByte(byte);                                 // 同步镜像到ESP8266 TCP链路
}

/**************************************************************************************
 * 描  述 : 本地调试字符串输出，不镜像到ESP8266
 **************************************************************************************/
void USART1_SendDebugStr(const char *str)
{
  while((str != 0) && (*str != '\0'))
  {
    USART1_SendDebugByte((uint8_t)*str);
    str++;
  }
}

/**************************************************************************************
 * 描  述 : 本地调试无符号整数输出，不镜像到ESP8266
 **************************************************************************************/
void USART1_SendDebugUint(uint32_t value)
{
  uint8_t buf[10];
  uint8_t len = 0;

  if(value == 0U)
  {
    USART1_SendDebugByte('0');
    return;
  }

  while((value > 0U) && (len < sizeof(buf)))
  {
    buf[len++] = (uint8_t)('0' + (value % 10U));
    value /= 10U;
  }

  while(len > 0U)
  {
    USART1_SendDebugByte(buf[--len]);
  }
}

/**************************************************************************************
 * 描  述 : USART1发送字符串
 * 入  参 : 无
 * 返回值 : 无
 **************************************************************************************/
void USART1_SendStr(uint8_t *str)
{
  while(0!=*str)              //判断发送有效字符
	{
    USART1_SendByte(*str);    //发送字符
    str++;
  }
}

/**************************************************************************************
 * 描  述 : USART1发送无符号整数
 **************************************************************************************/
void USART1_SendUint(uint32_t value)
{
  uint8_t buf[10];
  uint8_t len = 0;

  if(value == 0)
  {
    USART1_SendByte('0');
    return;
  }

  while((value > 0) && (len < sizeof(buf)))
  {
    buf[len++] = (uint8_t)('0' + (value % 10));
    value /= 10;
  }

  while(len > 0)
  {
    USART1_SendByte(buf[--len]);
  }
}

/**************************************************************************************
 * 描  述 : 主循环获取一帧串口命令
 * 入  参 : buf - 存放命令的缓冲区；size - 缓冲区大小
 * 返回值 : TRUE - 取到一帧命令；FALSE - 暂无新命令
 **************************************************************************************/
uint8_t USART1_GetCommand(uint8_t *buf, uint16_t size)
{
	uint16_t i, len;

	if((CmdReady == FALSE) || (buf == 0) || (size == 0))
	{
		return FALSE;
	}

	__disable_irq();                    //取数据期间关闭中断，避免缓冲区被改写
	len = RxIndex;
	if(len >= size)
	{
		len = (uint16_t)(size - 1);
	}
	for(i = 0; i < len; i++)
	{
		buf[i] = RxLine[i];
	}
	buf[len] = '\0';
	RxIndex = 0;                        //清空缓冲区，准备接收下一帧
	CmdReady = FALSE;
	__enable_irq();

	return TRUE;
}

/**************************************************************************************
 * 描  述 : USART1全局中断服务
 * 入  参 : 无
 * 返回值 : 无
 **************************************************************************************/
void USART1_IRQHandler(void)
{
	uint8_t ch;

	//1.先判断是不是 RXNE 中断。中断入口是"USART1 的全局中断"，里面可能挂着接收、发送、错误等多个源，必须分辨。
	if(USART_GetITStatus(USART1,USART_IT_RXNE)!= RESET)
	{
		//2.读 USART_ReceiveData。这一步读 DR，同时也把 RXNE 标志清掉了。
		ch = (uint8_t)USART_ReceiveData(USART1);      //通过外设USART1接收数据

		//3.把字节拼成一行。收到'}'或换行符，说明一帧命令结束。
		if(CmdReady == FALSE)
		{
			if((ch == '\r') || (ch == '\n'))          //回车/换行作为结束符
			{
				if(RxIndex > 0)
				{
					RxLine[RxIndex] = '\0';
					CmdReady = TRUE;
				}
			}
			else if(ch == '}')                         //JSON结尾括号，立即结算一帧
			{
				if(RxIndex < USART1_RX_BUF_SIZE)
				{
					RxLine[RxIndex++] = ch;
					RxLine[RxIndex] = '\0';
					CmdReady = TRUE;
				}
				else
				{
					RxIndex = 0;                            //超长，丢弃该帧
				}
			}
			else
			{
				if(RxIndex < USART1_RX_BUF_SIZE)
				{
					RxLine[RxIndex++] = ch;
				}
				else
				{
					RxIndex = 0;                            //超长，丢弃该帧
				}
			}
		}

		USART_ClearITPendingBit(USART1, USART_IT_RXNE);       //清除USART1的中断待处理位
	}
}


