CFLAGS ?= -O2 -g -Wall -Wextra
CFLAGS += -fPIC -pthread -Wno-format-truncation  # snprintf truncation in op2.c is deliberate

LIB = libj2534_openport2.so

$(LIB): op2.c j2534.h
	$(CC) $(CFLAGS) -shared -o $@ op2.c -pthread

# Standalone smoke test against real hardware (opens, reads version + VBATT).
test_op2: op2.c j2534.h test_op2.c
	$(CC) $(CFLAGS) -o $@ test_op2.c op2.c -pthread

install: $(LIB)
	install -Dm755 $(LIB) ~/.passthru/$(LIB)
	install -Dm644 openport2.json ~/.passthru/openport2.json

clean:
	rm -f $(LIB) test_op2

.PHONY: install clean
