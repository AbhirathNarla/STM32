/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "lora.h"
#include <string.h>
#include <stdio.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* 1 = handheld remote (sender), 0 = AGV-side contactor PCB (receiver) */
#define ROLE_SENDER       1

#define ACK_TIMEOUT_MS    500U
#define BTN_DEBOUNCE_MS   200U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
RTC_HandleTypeDef hrtc;

SUBGHZ_HandleTypeDef hsubghz;

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_RTC_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_SUBGHZ_Init(void);
/* USER CODE BEGIN PFP */
#if !ROLE_SENDER
static void rapid_blink_for_ms(uint32_t ms);
static void relay_start(void);
static void relay_tick(void);
static void led_tick(void);
static void handle_estop_on(void);
static void handle_estop_off(void);
static void send_ack(void);
#else
static void buttons_tick(void);
static void cmd_tick(void);
static void sender_led_tick(void);
#endif
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_RTC_Init();
  MX_USART1_UART_Init();
  MX_SUBGHZ_Init();
  /* USER CODE BEGIN 2 */
  HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_SET);

  const char *banner = ROLE_SENDER
      ? "\r\n=== LoRa node booting: SENDER ===\r\n"
      : "\r\n=== LoRa node booting: RECEIVER ===\r\n";
  HAL_UART_Transmit(&huart1, (const uint8_t *)banner, strlen(banner), HAL_MAX_DELAY);

  lora_init();

#if !ROLE_SENDER
  lora_recv_start();
  HAL_UART_Transmit(&huart1, (const uint8_t *)"RX armed, listening...\r\n", 24, HAL_MAX_DELAY);
  rapid_blink_for_ms(500);
  relay_start();

  #endif
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
#if (ROLE_SENDER == 1)
    buttons_tick();
    cmd_tick();
    sender_led_tick();
#else
    relay_tick();
    led_tick();

    uint8_t rx[16];
    uint8_t rx_len;
    int8_t  rssi, snr;
    if (lora_recv_poll(rx, sizeof(rx), &rx_len, &rssi, &snr))
    {
      char dbg[80];
      int dn = snprintf(dbg, sizeof(dbg),
                        "RX [%u B, RSSI %d dBm, SNR %d dB]\r\n",
                        (unsigned)rx_len, (int)rssi, (int)snr);
      HAL_UART_Transmit(&huart1, (const uint8_t *)dbg, dn, HAL_MAX_DELAY);

      if (rx_len == 4 &&
          rx[0] == 0xDE && rx[1] == 0xAD && rx[2] == 0xBE && rx[3] == 0xEF)
      {
        handle_estop_on();
        send_ack();
      }
      else if (rx_len == 4 &&
               rx[0] == 0xFE && rx[1] == 0xED && rx[2] == 0xBA && rx[3] == 0xAD)
      {
        handle_estop_off();
        send_ack();
      }
      else
      {
        HAL_UART_Transmit(&huart1, (const uint8_t *)"RX unknown payload\r\n", 20, HAL_MAX_DELAY);
      }
    }
    if (lora_crc_err_poll())
    {
      HAL_UART_Transmit(&huart1, (const uint8_t *)"RX CRC error\r\n", 14, HAL_MAX_DELAY);
    }
#endif
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSI|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS_PWR;
  RCC_OscInitStruct.LSIDiv = RCC_LSI_DIV1;
  RCC_OscInitStruct.HSEDiv = RCC_HSE_DIV1;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the SYSCLKSource, HCLK, PCLK1 and PCLK2 clocks dividers
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK3|RCC_CLOCKTYPE_HCLK
                              |RCC_CLOCKTYPE_SYSCLK|RCC_CLOCKTYPE_PCLK1
                              |RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSE;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.AHBCLK3Divider = RCC_SYSCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Enables the Clock Security System
  */
  HAL_RCC_EnableCSS();
}

/**
  * @brief RTC Initialization Function
  * @param None
  * @retval None
  */
static void MX_RTC_Init(void)
{

  /* USER CODE BEGIN RTC_Init 0 */

  /* USER CODE END RTC_Init 0 */

  RTC_TimeTypeDef sTime = {0};
  RTC_DateTypeDef sDate = {0};

  /* USER CODE BEGIN RTC_Init 1 */

  /* USER CODE END RTC_Init 1 */

  /** Initialize RTC Only
  */
  hrtc.Instance = RTC;
  hrtc.Init.HourFormat = RTC_HOURFORMAT_24;
  hrtc.Init.AsynchPrediv = 127;
  hrtc.Init.SynchPrediv = 255;
  hrtc.Init.OutPut = RTC_OUTPUT_DISABLE;
  hrtc.Init.OutPutRemap = RTC_OUTPUT_REMAP_NONE;
  hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
  hrtc.Init.OutPutType = RTC_OUTPUT_TYPE_OPENDRAIN;
  hrtc.Init.OutPutPullUp = RTC_OUTPUT_PULLUP_NONE;
  hrtc.Init.BinMode = RTC_BINARY_NONE;
  if (HAL_RTC_Init(&hrtc) != HAL_OK)
  {
    Error_Handler();
  }

  /* USER CODE BEGIN Check_RTC_BKUP */

  /* USER CODE END Check_RTC_BKUP */

  /** Initialize RTC and set the Time and Date
  */
  sTime.Hours = 0x0;
  sTime.Minutes = 0x0;
  sTime.Seconds = 0x0;
  sTime.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
  sTime.StoreOperation = RTC_STOREOPERATION_RESET;
  if (HAL_RTC_SetTime(&hrtc, &sTime, RTC_FORMAT_BCD) != HAL_OK)
  {
    Error_Handler();
  }
  sDate.WeekDay = RTC_WEEKDAY_MONDAY;
  sDate.Month = RTC_MONTH_JANUARY;
  sDate.Date = 0x1;
  sDate.Year = 0x0;

  if (HAL_RTC_SetDate(&hrtc, &sDate, RTC_FORMAT_BCD) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN RTC_Init 2 */

  /* USER CODE END RTC_Init 2 */

}

/**
  * @brief SUBGHZ Initialization Function
  * @param None
  * @retval None
  */
static void MX_SUBGHZ_Init(void)
{

  /* USER CODE BEGIN SUBGHZ_Init 0 */

  /* USER CODE END SUBGHZ_Init 0 */

  /* USER CODE BEGIN SUBGHZ_Init 1 */

  /* USER CODE END SUBGHZ_Init 1 */
  hsubghz.Init.BaudratePrescaler = SUBGHZSPI_BAUDRATEPRESCALER_8;
  if (HAL_SUBGHZ_Init(&hsubghz) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SUBGHZ_Init 2 */

  /* USER CODE END SUBGHZ_Init 2 */

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&huart1, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&huart1, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */
#if ROLE_SENDER
  /* Sender PCB has the FT231X TX/RX traces wired straight (TX-TX, RX-RX)
   * instead of crossed. Enable USART internal pin swap so PB6 acts as RX
   * and PB7 acts as TX, compensating for the layout error. */
  __HAL_UART_DISABLE(&huart1);
  SET_BIT(huart1.Instance->CR2, USART_CR2_SWAP);
  __HAL_UART_ENABLE(&huart1);
#endif
  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LED_Pin|Contactor_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, Pre_Relay_Pin|RF_CTRL1_Pin|RF_CTRL2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : BTN1_Pin */
  GPIO_InitStruct.Pin = BTN1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(BTN1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : BTN2_Pin */
  GPIO_InitStruct.Pin = BTN2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(BTN2_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LED_Pin Contactor_Pin */
  GPIO_InitStruct.Pin = LED_Pin|Contactor_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : Aux_Pin */
  GPIO_InitStruct.Pin = Aux_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(Aux_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : Pre_Relay_Pin RF_CTRL1_Pin RF_CTRL2_Pin */
  GPIO_InitStruct.Pin = Pre_Relay_Pin|RF_CTRL1_Pin|RF_CTRL2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
#if !ROLE_SENDER
/* ============================================================
 * Receiver-side: contactor PCB inside the AGV.
 * ============================================================ */
typedef enum {
  RELAY_IDLE,
  RELAY_PRECHARGE,   /* Pre_Relay ON, waiting 500 ms before closing contactor */
  RELAY_HOLD,        /* Pre_Relay + Contactor both ON, waiting 500 ms to drop Pre_Relay */
} relay_state_t;

static relay_state_t s_relay        = RELAY_IDLE;
static uint32_t      s_relay_t      = 0;
static uint32_t      s_rapid_until  = 0;
static uint32_t      s_led_edge     = 0;
static bool          s_estop_active = false;

static void rapid_blink_for_ms(uint32_t ms)
{
  s_rapid_until = HAL_GetTick() + ms;
}

/* Begin precharge -> contactor sequence. No-op if already running, or if the
 * aux contact says the contactor is already physically closed. */
static void relay_start(void)
{
  if (s_relay != RELAY_IDLE) return;
  if (HAL_GPIO_ReadPin(Aux_GPIO_Port, Aux_Pin) == GPIO_PIN_SET) return;

  HAL_GPIO_WritePin(Pre_Relay_GPIO_Port, Pre_Relay_Pin, GPIO_PIN_SET);
  s_relay_t = HAL_GetTick();
  s_relay   = RELAY_PRECHARGE;
}

static void relay_tick(void)
{
  uint32_t now = HAL_GetTick();
  switch (s_relay)
  {
    case RELAY_PRECHARGE:
      if ((int32_t)(now - s_relay_t) >= 500)
      {
        HAL_GPIO_WritePin(Contactor_GPIO_Port, Contactor_Pin, GPIO_PIN_SET);
        s_relay_t = now;
        s_relay   = RELAY_HOLD;
      }
      break;
    case RELAY_HOLD:
      if ((int32_t)(now - s_relay_t) >= 500)
      {
        HAL_GPIO_WritePin(Pre_Relay_GPIO_Port, Pre_Relay_Pin, GPIO_PIN_RESET);
        s_relay = RELAY_IDLE;
      }
      break;
    case RELAY_IDLE:
    default:
      break;
  }
}

static void led_tick(void)
{
  uint32_t now = HAL_GetTick();

  /* E-stop active dominates everything: solid ON. */
  if (s_estop_active)
  {
    HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_SET);
    s_led_edge = now;
    return;
  }

  /* Rapid 10 Hz override — used at boot. */
  if ((int32_t)(s_rapid_until - now) > 0)
  {
    if ((int32_t)(now - s_led_edge) >= 0)
    {
      HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
      s_led_edge = now + 50;   /* 10 Hz */
    }
    return;
  }

  /* Steady state: LED reflects whether the contactor is actually closed. */
  if (HAL_GPIO_ReadPin(Aux_GPIO_Port, Aux_Pin) == GPIO_PIN_SET)
  {
    if ((int32_t)(now - s_led_edge) >= 0)
    {
      HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
      s_led_edge = now + 1000;
    }
  }
  else
  {
    HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_RESET);
    s_led_edge = now;
  }
}

static void handle_estop_on(void)
{
  s_estop_active = true;
  /* Force everything OFF immediately, regardless of what the relay state machine
   * was doing. Cancel any in-progress precharge. */
  HAL_GPIO_WritePin(Contactor_GPIO_Port, Contactor_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(Pre_Relay_GPIO_Port, Pre_Relay_Pin, GPIO_PIN_RESET);
  s_relay = RELAY_IDLE;
  HAL_UART_Transmit(&huart1, (const uint8_t *)"Estop ON!\r\n", 11, HAL_MAX_DELAY);
}

static void handle_estop_off(void)
{
  s_estop_active = false;
  relay_start();   /* idempotent — kicks off precharge if contactor is currently open */
  HAL_UART_Transmit(&huart1, (const uint8_t *)"estop released\r\n", 16, HAL_MAX_DELAY);
}

static void send_ack(void)
{
  static const uint8_t ack[2] = { 0x67, 0x69 };
  lora_send(ack, sizeof(ack));
  lora_recv_start();   /* re-arm RX after TX took us to standby */
}

#else  /* ROLE_SENDER ============================================ */
/* ============================================================
 * Sender-side: handheld remote with BTN1/BTN2.
 * ============================================================ */
typedef enum {
  CMD_NONE,
  CMD_ESTOP_ON,
  CMD_ESTOP_OFF,
} cmd_t;

static cmd_t         s_cmd_pending  = CMD_NONE;
static bool          s_estop_active = false;
static bool          s_first_send   = false;
static uint32_t      s_last_send_t  = 0;
static uint32_t      s_led_edge_s   = 0;
static uint32_t      s_last_btn_t   = 0;
static GPIO_PinState s_prev_btn1    = GPIO_PIN_RESET;
static GPIO_PinState s_prev_btn2    = GPIO_PIN_RESET;

static void buttons_tick(void)
{
  GPIO_PinState b1 = HAL_GPIO_ReadPin(BTN1_GPIO_Port, BTN1_Pin);
  GPIO_PinState b2 = HAL_GPIO_ReadPin(BTN2_GPIO_Port, BTN2_Pin);

  /* Active-high (pull-down + button to VCC). Press = rising edge. */
  bool b1_press = (b1 == GPIO_PIN_SET) && (s_prev_btn1 == GPIO_PIN_RESET);
  bool b2_press = (b2 == GPIO_PIN_SET) && (s_prev_btn2 == GPIO_PIN_RESET);
  s_prev_btn1 = b1;
  s_prev_btn2 = b2;

  if (s_cmd_pending != CMD_NONE) return;   /* busy; ignore presses */

  uint32_t now = HAL_GetTick();
  if ((now - s_last_btn_t) < BTN_DEBOUNCE_MS) return;

  if (b1_press)
  {
    HAL_UART_Transmit(&huart1, (const uint8_t *)"BTN1: arming Estop ON\r\n", 23, HAL_MAX_DELAY);
    s_cmd_pending = CMD_ESTOP_ON;
    s_first_send  = true;
    s_last_btn_t  = now;
  }
  else if (b2_press)
  {
    if (!s_estop_active)
    {
      HAL_UART_Transmit(&huart1, (const uint8_t *)"BTN2 ignored (Estop not active)\r\n", 33, HAL_MAX_DELAY);
      s_last_btn_t = now;
      return;
    }
    HAL_UART_Transmit(&huart1, (const uint8_t *)"BTN2: arming Estop release\r\n", 28, HAL_MAX_DELAY);
    s_cmd_pending = CMD_ESTOP_OFF;
    s_first_send  = true;
    s_last_btn_t  = now;
  }
}

static void cmd_send_now(void)
{
  static const uint8_t pkt_on[4]  = { 0xDE, 0xAD, 0xBE, 0xEF };
  static const uint8_t pkt_off[4] = { 0xFE, 0xED, 0xBA, 0xAD };
  if (s_cmd_pending == CMD_ESTOP_ON)       lora_send(pkt_on,  sizeof(pkt_on));
  else if (s_cmd_pending == CMD_ESTOP_OFF) lora_send(pkt_off, sizeof(pkt_off));
  lora_recv_start();
  s_last_send_t = HAL_GetTick();
}

static void cmd_tick(void)
{
  if (s_cmd_pending == CMD_NONE) return;

  uint32_t now = HAL_GetTick();
  if (s_first_send || (int32_t)(now - s_last_send_t) >= (int32_t)ACK_TIMEOUT_MS)
  {
    const char *what = (s_cmd_pending == CMD_ESTOP_ON) ? "Estop ON" : "Estop OFF";
    char log[64];
    int ln = snprintf(log, sizeof(log), "%s %s\r\n",
                      s_first_send ? "TX" : "RETRY", what);
    HAL_UART_Transmit(&huart1, (const uint8_t *)log, ln, HAL_MAX_DELAY);
    cmd_send_now();
    s_first_send = false;
  }

  uint8_t rx[16]; uint8_t rx_len; int8_t rssi, snr;
  if (lora_recv_poll(rx, sizeof(rx), &rx_len, &rssi, &snr))
  {
    if (rx_len == 2 && rx[0] == 0x67 && rx[1] == 0x69)
    {
      char log[64];
      int ln = snprintf(log, sizeof(log), "ACK [RSSI %d, SNR %d]\r\n",
                        (int)rssi, (int)snr);
      HAL_UART_Transmit(&huart1, (const uint8_t *)log, ln, HAL_MAX_DELAY);

      if (s_cmd_pending == CMD_ESTOP_ON)  s_estop_active = true;
      if (s_cmd_pending == CMD_ESTOP_OFF) s_estop_active = false;
      s_cmd_pending = CMD_NONE;
    }
    /* unknown RX while waiting: ignore, keep waiting / retrying */
  }
}

static void sender_led_tick(void)
{
  uint32_t now = HAL_GetTick();

  if (s_cmd_pending != CMD_NONE)
  {
    /* Awaiting ACK: 10 Hz rapid blink. */
    if ((int32_t)(now - s_led_edge_s) >= 0)
    {
      HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
      s_led_edge_s = now + 50;
    }
    return;
  }

  if (s_estop_active)
  {
    /* Confirmed E-stop: solid ON. */
    HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_SET);
    s_led_edge_s = now;
    return;
  }

  /* Idle: 1 Hz blink. */
  if ((int32_t)(now - s_led_edge_s) >= 0)
  {
    HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
    s_led_edge_s = now + 500;
  }
}
#endif
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
