cmake_minimum_required(VERSION 3.22)
project(weigh C ASM)
set(CMAKE_C_STANDARD 11)
set(HAL Drivers/STM32F1xx_HAL_Driver)
set(CPU -mcpu=cortex-m3 -mthumb)

add_executable(weigh.elf
  core/main.c core/system_stm32f1xx.c core/startup_stm32f103xb.s port/port_stm32.c
  src/ads1232.c src/scale.c src/app.c src/cli.c src/storage.c
  ${HAL}/Src/stm32f1xx_hal.c ${HAL}/Src/stm32f1xx_hal_cortex.c
  ${HAL}/Src/stm32f1xx_hal_rcc.c ${HAL}/Src/stm32f1xx_hal_rcc_ex.c
  ${HAL}/Src/stm32f1xx_hal_gpio.c ${HAL}/Src/stm32f1xx_hal_gpio_ex.c
  ${HAL}/Src/stm32f1xx_hal_dma.c ${HAL}/Src/stm32f1xx_hal_flash.c
  ${HAL}/Src/stm32f1xx_hal_flash_ex.c ${HAL}/Src/stm32f1xx_hal_pwr.c
  ${HAL}/Src/stm32f1xx_hal_exti.c ${HAL}/Src/stm32f1xx_hal_uart.c ${HAL}/Src/stm32f1xx_hal_iwdg.c)
option(PINS_CONFIRMED "Pin map verified on the board" OFF)
if(PINS_CONFIRMED)
  target_compile_definitions(weigh.elf PRIVATE PINS_CONFIRMED)
endif()
target_include_directories(weigh.elf PRIVATE inc core ${HAL}/Inc
  Drivers/CMSIS/Include Drivers/CMSIS/Device/ST/STM32F1xx/Include)
target_compile_definitions(weigh.elf PRIVATE STM32F103xB USE_HAL_DRIVER)
target_compile_options(weigh.elf PRIVATE ${CPU} -Wall -ffunction-sections -fdata-sections)
target_link_options(weigh.elf PRIVATE ${CPU}
  -T${CMAKE_SOURCE_DIR}/core/STM32F103C8_FLASH.ld
  --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections,--print-memory-usage)
set_property(TARGET weigh.elf APPEND PROPERTY LINK_DEPENDS
  ${CMAKE_SOURCE_DIR}/core/STM32F103C8_FLASH.ld)
target_link_libraries(weigh.elf PRIVATE m)
