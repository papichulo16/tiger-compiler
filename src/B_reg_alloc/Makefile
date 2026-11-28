INTF_DIR := intf/
IMPL_DIR := impl/
BUILD_DIR := build/

SRCS := $(shell find $(IMPL_DIR) -name '*.c')
OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(SRCS))

CFLAGS := -I $(INTF_DIR) -g
CC := gcc

tiger:  y.tab.o lex.yy.o $(OBJS)
	$(CC) -o tiger -g y.tab.o lex.yy.o $(OBJS) $(CFLAGS)
	mv y.tab.c y.tab.h y.tab.o lex.yy.c lex.yy.o $(BUILD_DIR)

y.tab.o: y.tab.c
	$(CC) -g -c y.tab.c $(CFLAGS)

y.tab.c: impl/frontend/tiger.grm
	yacc -dv impl/frontend/tiger.grm 

y.tab.h: y.tab.c
	echo "y.tab.h was created at the same time as y.tab.c"

lex.yy.o: lex.yy.c y.tab.h $(INTF_DIR)errormsg.h $(INTF_DIR)util.h
	$(CC) -g -c lex.yy.c $(CFLAGS)

lex.yy.c: impl/frontend/tiger.lex
	lex impl/frontend/tiger.lex

$(BUILD_DIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean: 
	rm -rf tiger build *.o *.s y.tab.c y.tab.h lex.yy.c *.out out y.output

