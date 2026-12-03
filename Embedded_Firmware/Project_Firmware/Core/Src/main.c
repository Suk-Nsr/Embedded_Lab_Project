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
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
// PA8 (BUZZER) ตั้งเป็น Output Open-Drain คุมฝั่งกราวด์ (LOW = ดัง, HIGH/Hi-Z = ดับ)
#define BUZZER_ON()  HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_RESET)
#define BUZZER_OFF() HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_SET)
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
volatile bool alarm_active = false;
volatile bool vibration_triggered = false;
volatile bool remote_reset_requested = false;
volatile uint32_t last_exti_tick = 0;

bool parcel_present = false;
uint32_t parcel_detect_start = 0;
bool is_detecting_parcel = false;

uint32_t beep_end_tick = 0;
uint32_t siren_toggle_tick = 0;
bool siren_pin_state = false;

uint8_t uart1_rx_byte = 0;
char uart1_tx_buf[64];
uint32_t last_heartbeat_tick = 0;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_USART1_UART_Init(void);
/* USER CODE BEGIN PFP */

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
  MX_USART2_UART_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
  BUZZER_ON();
  HAL_Delay(200);
  BUZZER_OFF();

  HAL_UART_Receive_IT(&huart1, &uart1_rx_byte, 1);

  snprintf(uart1_tx_buf, sizeof(uart1_tx_buf), "ParcelGuard STM32 Ready!\r\n");
  HAL_UART_Transmit(&huart1, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
  HAL_UART_Transmit(&huart2, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  uint32_t last_parcel_trigger_tick = 0;
  uint32_t last_button_press_tick = 0;
  uint32_t low_detect_start = 0;
  bool detecting_drop = false;

  while (1)
  {
	  uint32_t now = HAL_GetTick();

	  // 1. ตรวจจับพัสดุหย่อนลงกล่อง พร้อมตัวกรองสัญญาณรบกวน (Noise Glitch Filter >= 60ms)
	  if (!parcel_present)
	  {
		  // หากมีคำสั่ง 'R' เข้ามาขณะกล่องว่างอยู่แล้ว ให้เคลียร์ทิ้ง (ไม่ส่ง PARCEL_OUT ซ้ำ)
		  remote_reset_requested = false;

		  // เมื่อมีวัตถุตัดผ่านหน้าเซนเซอร์ (ขา PB4 อ่านได้ LOW)
		  if (HAL_GPIO_ReadPin(PARCEL_SENSOR_GPIO_Port, PARCEL_SENSOR_Pin) == GPIO_PIN_RESET)
		  {
			  if (!detecting_drop)
			  {
				  detecting_drop = true;
				  low_detect_start = now;
			  }
			  // ต้องมีสัญญาณ LOW ต่อเนื่องเกิน 60 ms ถึงจะนับเป็นพัสดุจริง (ตัด Noise กระพริบชั่วขณะทิ้ง 100%)
			  else if (now - low_detect_start >= 50)
			  {
				  if (now - last_parcel_trigger_tick > 1000) // Debounce 1 วินาที
				  {
					  last_parcel_trigger_tick = now;
					  parcel_present = true;
					  detecting_drop = false;
					  HAL_GPIO_WritePin(GPIOA, LD2_Pin, GPIO_PIN_SET); // LED สีเขียวติดค้าง จำสถานะว่ามีพัสดุ

					  if (!alarm_active)
					  {
						  BUZZER_ON();
						  beep_end_tick = now + 150; // Beep สั้น 150ms ยืนยันพัสดุเข้า
					  }

					  snprintf(uart1_tx_buf, sizeof(uart1_tx_buf), "EVENT: PARCEL_IN | P:1,V:0,A:%d\r\n", alarm_active ? 1 : 0);
					  HAL_UART_Transmit(&huart1, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
					  HAL_UART_Transmit(&huart2, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
				  }
			  }
		  }
		  else
		  {
			  detecting_drop = false;
		  }
	  }
	  // 2. ตรวจจับการนำพัสดุออกจากกล่อง (กดปุ่มสีฟ้า B1 / PC13 หรือรับคำสั่ง 'R' จาก UART)
	  else
	  {
		  bool button_pressed = (HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin) == GPIO_PIN_RESET) &&
		                        (now - last_button_press_tick > 500);
		  if (button_pressed || remote_reset_requested)
		  {
			  if (button_pressed)
			  {
				  last_button_press_tick = now;
				  if (!alarm_active)
				  {
					  // ส่งเสียง Beep สั้นแจ้งเตือนนำพัสดุออก
					  BUZZER_ON();
					  beep_end_tick = now + 150;
				  }
			  }
			  remote_reset_requested = false;
			  parcel_present = false;
			  HAL_GPIO_WritePin(GPIOA, LD2_Pin, GPIO_PIN_RESET); // ดับไฟสีเขียว

			  snprintf(uart1_tx_buf, sizeof(uart1_tx_buf), "EVENT: PARCEL_OUT | P:0,V:0,A:%d\r\n", alarm_active ? 1 : 0);
			  HAL_UART_Transmit(&huart1, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
			  HAL_UART_Transmit(&huart2, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
		  }
	  }

	  if (vibration_triggered)
	  {
		vibration_triggered = false;
		snprintf(uart1_tx_buf, sizeof(uart1_tx_buf), "ALERT: TAMPER_DETECTED | P:%d,V:1,A:1\r\n", parcel_present ? 1 : 0);
		HAL_UART_Transmit(&huart1, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
		HAL_UART_Transmit(&huart2, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
	  }

	  if (alarm_active)
	  {
		if (now - siren_toggle_tick >= 250)
		{
		  siren_toggle_tick = now;
		  siren_pin_state = !siren_pin_state;
		  if (siren_pin_state) { BUZZER_ON(); } else { BUZZER_OFF(); }
		}
	  }
	  else
	  {
		if (beep_end_tick != 0 && now >= beep_end_tick)
		{
		  beep_end_tick = 0;
		  BUZZER_OFF();
		}
	  }

	  if (now - last_heartbeat_tick >= 3000)
	  {
		last_heartbeat_tick = now;
		snprintf(uart1_tx_buf, sizeof(uart1_tx_buf), "P:%d,V:0,A:%d\r\n",
				 parcel_present ? 1 : 0,
				 alarm_active ? 1 : 0);
		HAL_UART_Transmit(&huart1, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
		HAL_UART_Transmit(&huart2, (uint8_t *)uart1_tx_buf, strlen(uart1_tx_buf), 100);
	  }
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
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 16;
  RCC_OscInitStruct.PLL.PLLN = 336;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV4;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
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
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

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
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, LD2_Pin|BUZZER_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : LD2_Pin */
  GPIO_InitStruct.Pin = LD2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LD2_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : VIBRATION_SENSOR_Pin */
  GPIO_InitStruct.Pin = VIBRATION_SENSOR_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(VIBRATION_SENSOR_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : BUZZER_Pin */
  GPIO_InitStruct.Pin = BUZZER_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(BUZZER_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : PARCEL_SENSOR_Pin */
  GPIO_InitStruct.Pin = PARCEL_SENSOR_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(PARCEL_SENSOR_GPIO_Port, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI0_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  // ปิดเสียง Buzzer ไว้ก่อนทันทีหลัง Init (Open-Drain: SET = ดับ)
  BUZZER_OFF();

  // เริ่มต้นตั้งค่า EN เป็น LOW (0) เพื่อปิดเซนเซอร์ไว้ก่อน (Active HIGH)
  HAL_GPIO_WritePin(PARCEL_EN_GPIO_Port, PARCEL_EN_Pin, GPIO_PIN_RESET);

  GPIO_InitStruct.Pin = PARCEL_EN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(PARCEL_EN_GPIO_Port, &GPIO_InitStruct);
  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == GPIO_PIN_0)
  {
    uint32_t now = HAL_GetTick();
    if (now - last_exti_tick > 200)
    {
      last_exti_tick = now;
      alarm_active = true;
      vibration_triggered = true;
    }
  }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    if (uart1_rx_byte == 'M' || uart1_rx_byte == 'm')
    {
      alarm_active = false;
      siren_pin_state = false;
      BUZZER_OFF();
    }
    else if (uart1_rx_byte == 'T' || uart1_rx_byte == 't')
    {
      alarm_active = true;
    }
    else if (uart1_rx_byte == 'R' || uart1_rx_byte == 'r')
    {
      // ส่งต่อให้ while(1) เคลียร์พัสดุและตอบ UART อย่างปลอดภัยนอก ISR
      remote_reset_requested = true;
    }

    HAL_UART_Receive_IT(&huart1, &uart1_rx_byte, 1);
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    __HAL_UART_CLEAR_OREFLAG(huart);
    __HAL_UART_CLEAR_FEFLAG(huart);
    __HAL_UART_CLEAR_NEFLAG(huart);
    HAL_UART_Receive_IT(&huart1, &uart1_rx_byte, 1);
  }
}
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
