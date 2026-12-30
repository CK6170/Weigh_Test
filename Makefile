test:
	gcc -std=c11 -Wall -Wextra -Werror -Itests/fake_hal -Iinc src/*.c port/port_stm32.c tests/test.c tests/test_uart.c tests/test_sim.c -lm -o test_bin
	./test_bin
	gcc -std=c11 -Wall -Wextra -Werror -Itests/fake_hal -Iinc tests/test_startup.c -o test_startup_bin
	./test_startup_bin

sim:
	gcc -g -O0 -std=c11 -Wall -Iinc src/*.c tools/sim.c -lm -o sim_bin
	./sim_bin
