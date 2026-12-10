/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32u3xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */
void SystemClock_Config(void);
/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define LCD_DC_PIN_Pin GPIO_PIN_0
#define LCD_DC_PIN_GPIO_Port GPIOA
#define LCD_RST_PIN_Pin GPIO_PIN_2
#define LCD_RST_PIN_GPIO_Port GPIOA
#define BTN_HARDLEFT_Pin GPIO_PIN_3
#define BTN_HARDLEFT_GPIO_Port GPIOA
#define LCD_CS_PIN_Pin GPIO_PIN_4
#define LCD_CS_PIN_GPIO_Port GPIOA
#define BTN_HARDRIGHT_Pin GPIO_PIN_6
#define BTN_HARDRIGHT_GPIO_Port GPIOA
#define PWR_DS3231_Pin GPIO_PIN_0
#define PWR_DS3231_GPIO_Port GPIOB
#define BTN_A_Pin GPIO_PIN_12
#define BTN_A_GPIO_Port GPIOB
#define BTN_PUSH_Pin GPIO_PIN_8
#define BTN_PUSH_GPIO_Port GPIOA
#define BTN_PUSH_EXTI_IRQn EXTI8_IRQn
#define BTN_SLIGHTRIGHT_Pin GPIO_PIN_9
#define BTN_SLIGHTRIGHT_GPIO_Port GPIOA
#define BTN_SLIGHTLEFT_Pin GPIO_PIN_3
#define BTN_SLIGHTLEFT_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
