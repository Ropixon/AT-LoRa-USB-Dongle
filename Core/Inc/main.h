/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2024 STMicroelectronics.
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
#include "stm32l0xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "cmsis_os.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "FreeRTOSConfig.h"
#include "task.h"
#include "timers.h"
#include "stm32l0xx.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "core_cm0plus.h"
#include "Constrain.h"
#include <unistd.h>
#include <stdlib.h>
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

#include "app_common.h"

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define aux8_Pin GPIO_PIN_2
#define aux8_GPIO_Port GPIOA
#define aux7_Pin GPIO_PIN_3
#define aux7_GPIO_Port GPIOA
#define SX1262_NSS_Pin GPIO_PIN_4
#define SX1262_NSS_GPIO_Port GPIOA
#define SX1262_RESET_Pin GPIO_PIN_1
#define SX1262_RESET_GPIO_Port GPIOB
#define SX1262_DIO1_Pin GPIO_PIN_2
#define SX1262_DIO1_GPIO_Port GPIOB
#define SX1262_DIO1_EXTI_IRQn EXTI2_3_IRQn
#define SX1262_BUSY_Pin GPIO_PIN_10
#define SX1262_BUSY_GPIO_Port GPIOB
#define LED_GREEN_Pin GPIO_PIN_15
#define LED_GREEN_GPIO_Port GPIOB
#define SX1262_RF_SW_Pin GPIO_PIN_12
#define SX1262_RF_SW_GPIO_Port GPIOB
#define aux4_Pin GPIO_PIN_12
#define aux4_GPIO_Port GPIOA
#define aux3_Pin GPIO_PIN_3
#define aux3_GPIO_Port GPIOB
#define aux2_Pin GPIO_PIN_4
#define aux2_GPIO_Port GPIOB
#define LED_BLUE_Pin GPIO_PIN_5
#define LED_BLUE_GPIO_Port GPIOB
#define aux6_Pin GPIO_PIN_6
#define aux6_GPIO_Port GPIOB
#define aux5_Pin GPIO_PIN_7
#define aux5_GPIO_Port GPIOB
#define aux1_Pin GPIO_PIN_9
#define aux1_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* Include hardware configuration - must be after pin definitions above */
#include "hw_config.h"

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
