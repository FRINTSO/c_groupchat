all : build
.PHONE : all

build:
	clang --debug server.c -o hostgc
	clang --debug client.c -o gc

clean:
	rm hostgc gc
