all: main
ins.h: generate_headers.py
	python generate_headers.py > ins.h
main: main.c ins.h
	gcc -o main main.c


