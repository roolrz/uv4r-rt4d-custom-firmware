#ifndef RADIO_AT32_CONFIG_H
#define RADIO_AT32_CONFIG_H

#define HEXT_VALUE 8000000u
#define HEXT_STARTUP_TIMEOUT 0x3000u
#define HICK_VALUE 8000000u
#define LEXT_VALUE 32768u

#define CRM_MODULE_ENABLED
#define GPIO_MODULE_ENABLED
#define USART_MODULE_ENABLED
#define FLASH_MODULE_ENABLED
#define ADC_MODULE_ENABLED
#define SPI_MODULE_ENABLED

#include "at32f423_crm.h"
#include "at32f423_gpio.h"
#include "at32f423_usart.h"
#include "at32f423_flash.h"
#include "at32f423_adc.h"
#include "at32f423_spi.h"
#include "at32f423_tmr.h"

#endif
