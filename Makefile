test:
	gcc -std=c11 -Wall -Wextra -Werror -Iinc src/*.c tests/test.c -lm -o test_bin
	./test_bin
