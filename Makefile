test:
	gcc -std=c11 -Wall -Wextra -Werror -Iinc src/*.c tests/test.c -lm -o test_bin
	./test_bin

sim:
	gcc -g -O0 -std=c11 -Wall -Iinc src/*.c tools/sim.c -lm -o sim_bin
	./sim_bin
