################################################################################
# Automatically-generated file. Do not edit!
# Toolchain: GNU Tools for STM32 (14.3.rel1)
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../Src/adc.c \
../Src/clock_port_display.c \
../Src/clock_port_font.c \
../Src/clock_port_game.c \
../Src/clock_port_games.c \
../Src/clock_port_gl.c \
../Src/clock_port_i2c3.c \
../Src/clock_port_math.c \
../Src/clock_port_rtc.c \
../Src/clock_port_sensors.c \
../Src/clock_port_ui.c \
../Src/game_asteroids.c \
../Src/game_copter.c \
../Src/game_dino.c \
../Src/game_hopper.c \
../Src/game_invaders.c \
../Src/game_lander.c \
../Src/game_pong.c \
../Src/game_qix.c \
../Src/game_snake.c \
../Src/game_tetris.c \
../Src/gpdma.c \
../Src/gpio.c \
../Src/i2c.c \
../Src/icache.c \
../Src/main.c \
../Src/rtc.c \
../Src/spi.c \
../Src/stm32u3xx_hal_msp.c \
../Src/stm32u3xx_it.c \
../Src/syscalls.c \
../Src/sysmem.c \
../Src/system_stm32u3xx.c 

OBJS += \
./Src/adc.o \
./Src/clock_port_display.o \
./Src/clock_port_font.o \
./Src/clock_port_game.o \
./Src/clock_port_games.o \
./Src/clock_port_gl.o \
./Src/clock_port_i2c3.o \
./Src/clock_port_math.o \
./Src/clock_port_rtc.o \
./Src/clock_port_sensors.o \
./Src/clock_port_ui.o \
./Src/game_asteroids.o \
./Src/game_copter.o \
./Src/game_dino.o \
./Src/game_hopper.o \
./Src/game_invaders.o \
./Src/game_lander.o \
./Src/game_pong.o \
./Src/game_qix.o \
./Src/game_snake.o \
./Src/game_tetris.o \
./Src/gpdma.o \
./Src/gpio.o \
./Src/i2c.o \
./Src/icache.o \
./Src/main.o \
./Src/rtc.o \
./Src/spi.o \
./Src/stm32u3xx_hal_msp.o \
./Src/stm32u3xx_it.o \
./Src/syscalls.o \
./Src/sysmem.o \
./Src/system_stm32u3xx.o 

C_DEPS += \
./Src/adc.d \
./Src/clock_port_display.d \
./Src/clock_port_font.d \
./Src/clock_port_game.d \
./Src/clock_port_games.d \
./Src/clock_port_gl.d \
./Src/clock_port_i2c3.d \
./Src/clock_port_math.d \
./Src/clock_port_rtc.d \
./Src/clock_port_sensors.d \
./Src/clock_port_ui.d \
./Src/game_asteroids.d \
./Src/game_copter.d \
./Src/game_dino.d \
./Src/game_hopper.d \
./Src/game_invaders.d \
./Src/game_lander.d \
./Src/game_pong.d \
./Src/game_qix.d \
./Src/game_snake.d \
./Src/game_tetris.d \
./Src/gpdma.d \
./Src/gpio.d \
./Src/i2c.d \
./Src/icache.d \
./Src/main.d \
./Src/rtc.d \
./Src/spi.d \
./Src/stm32u3xx_hal_msp.d \
./Src/stm32u3xx_it.d \
./Src/syscalls.d \
./Src/sysmem.d \
./Src/system_stm32u3xx.d 


# Each subdirectory must supply rules for building sources it contributes
Src/%.o Src/%.su Src/%.cyclo: ../Src/%.c Src/subdir.mk
	arm-none-eabi-gcc "$<" -mcpu=cortex-m33 -std=gnu11 -DUSE_HAL_DRIVER -DSTM32U375xx -c -I../Inc -I../Drivers/STM32U3xx_HAL_Driver/Inc -I../Drivers/STM32U3xx_HAL_Driver/Inc/Legacy -I../Drivers/CMSIS/Device/ST/STM32U3xx/Include -I../Drivers/CMSIS/Include -Ofast -ffunction-sections -fdata-sections -Wall -fstack-usage -fcyclomatic-complexity -ftls-model=local-exec -MMD -MP -MF"$(@:%.o=%.d)" -MT"$@" --specs=nano.specs -mfpu=fpv5-sp-d16 -mfloat-abi=hard -mthumb -o "$@"

clean: clean-Src

clean-Src:
	-$(RM) ./Src/adc.cyclo ./Src/adc.d ./Src/adc.o ./Src/adc.su ./Src/clock_port_display.cyclo ./Src/clock_port_display.d ./Src/clock_port_display.o ./Src/clock_port_display.su ./Src/clock_port_font.cyclo ./Src/clock_port_font.d ./Src/clock_port_font.o ./Src/clock_port_font.su ./Src/clock_port_game.cyclo ./Src/clock_port_game.d ./Src/clock_port_game.o ./Src/clock_port_game.su ./Src/clock_port_games.cyclo ./Src/clock_port_games.d ./Src/clock_port_games.o ./Src/clock_port_games.su ./Src/clock_port_gl.cyclo ./Src/clock_port_gl.d ./Src/clock_port_gl.o ./Src/clock_port_gl.su ./Src/clock_port_i2c3.cyclo ./Src/clock_port_i2c3.d ./Src/clock_port_i2c3.o ./Src/clock_port_i2c3.su ./Src/clock_port_math.cyclo ./Src/clock_port_math.d ./Src/clock_port_math.o ./Src/clock_port_math.su ./Src/clock_port_rtc.cyclo ./Src/clock_port_rtc.d ./Src/clock_port_rtc.o ./Src/clock_port_rtc.su ./Src/clock_port_sensors.cyclo ./Src/clock_port_sensors.d ./Src/clock_port_sensors.o ./Src/clock_port_sensors.su ./Src/clock_port_ui.cyclo ./Src/clock_port_ui.d ./Src/clock_port_ui.o ./Src/clock_port_ui.su ./Src/game_asteroids.cyclo ./Src/game_asteroids.d ./Src/game_asteroids.o ./Src/game_asteroids.su ./Src/game_copter.cyclo ./Src/game_copter.d ./Src/game_copter.o ./Src/game_copter.su ./Src/game_dino.cyclo ./Src/game_dino.d ./Src/game_dino.o ./Src/game_dino.su ./Src/game_hopper.cyclo ./Src/game_hopper.d ./Src/game_hopper.o ./Src/game_hopper.su ./Src/game_invaders.cyclo ./Src/game_invaders.d ./Src/game_invaders.o ./Src/game_invaders.su ./Src/game_lander.cyclo ./Src/game_lander.d ./Src/game_lander.o ./Src/game_lander.su ./Src/game_pong.cyclo ./Src/game_pong.d ./Src/game_pong.o ./Src/game_pong.su ./Src/game_qix.cyclo ./Src/game_qix.d ./Src/game_qix.o ./Src/game_qix.su ./Src/game_snake.cyclo ./Src/game_snake.d ./Src/game_snake.o ./Src/game_snake.su ./Src/game_tetris.cyclo ./Src/game_tetris.d ./Src/game_tetris.o ./Src/game_tetris.su ./Src/gpdma.cyclo ./Src/gpdma.d ./Src/gpdma.o ./Src/gpdma.su ./Src/gpio.cyclo ./Src/gpio.d ./Src/gpio.o ./Src/gpio.su ./Src/i2c.cyclo ./Src/i2c.d ./Src/i2c.o ./Src/i2c.su ./Src/icache.cyclo ./Src/icache.d ./Src/icache.o ./Src/icache.su ./Src/main.cyclo ./Src/main.d ./Src/main.o ./Src/main.su ./Src/rtc.cyclo ./Src/rtc.d ./Src/rtc.o ./Src/rtc.su ./Src/spi.cyclo ./Src/spi.d ./Src/spi.o ./Src/spi.su ./Src/stm32u3xx_hal_msp.cyclo ./Src/stm32u3xx_hal_msp.d ./Src/stm32u3xx_hal_msp.o ./Src/stm32u3xx_hal_msp.su ./Src/stm32u3xx_it.cyclo ./Src/stm32u3xx_it.d ./Src/stm32u3xx_it.o ./Src/stm32u3xx_it.su ./Src/syscalls.cyclo ./Src/syscalls.d ./Src/syscalls.o ./Src/syscalls.su ./Src/sysmem.cyclo ./Src/sysmem.d ./Src/sysmem.o ./Src/sysmem.su ./Src/system_stm32u3xx.cyclo ./Src/system_stm32u3xx.d ./Src/system_stm32u3xx.o ./Src/system_stm32u3xx.su

.PHONY: clean-Src

