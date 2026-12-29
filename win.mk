_CFLAGS = -O2 -Wall -Wextra -fno-strict-aliasing -fno-exceptions \
	-DDEBUG -fPIC #-DNDEBUG -g

CFLAGS = $(_CFLAGS) -std=c11
CXXFLAGS = $(_CFLAGS) -std=c++14 -fno-rtti
LDFLAGS = -s #-Wl,--trace

INCLUDE = -Iinclude -Isrc \
	-Ijwcxx/jwcxx-core/include \
	-Ijwcxx/jwstrm-core/include \
	-Ijwcxx/jwcxx-utils/include \
	-Ijwcxx/include-win32

CXX_INCLUDE = -IC:/John_Wood/DevTools/etl/etl-20.49.0/include


SRC = src
BUILD = build
TESTS = tests
BIN = bin
LIB = lib
LDLIB = -Llib -Ljwcxx/lib-win32
LD_C_LIBS = -lmman -lz
LD_CXX_LIBS = -lgcc -lgcc_s -lstdc++ -lfmt -ljwstrm1 -ljwcxx


CC = gcc
# C:/John_Wood/DevTools/w64devkit/bin/gcc
CXX = g++

all: $(BIN)/libjwmalloc.dll $(BIN)/tsma

$(BUILD)/jwmalloc.o: $(SRC)/jwmem/malloc.c | $(BUILD)
	$(CC) -c $< -o $@ $(CFLAGS) $(INCLUDE)

$(BIN)/libjwmalloc.dll: $(BUILD)/jwmalloc.o | $(BIN)
	$(CC) -shared $^ -o $@ $(LDFLAGS) $(LDLIB) $(LD_C_LIBS) $(LD_CXX_LIBS) \
		-Wl,--kill-at \
		-Wl,--out-implib,$(LIB)/libjwmalloc.dll.a \
		-Wl,--output-def,$(LIB)/libjwmalloc.dll.def

$(BIN)/tsma: $(TESTS)/tsma.cxx | $(BIN)
	$(CXX) $^ -o $@ $(CXXFLAGS) $(INCLUDE) $(LDFLAGS) $(LDLIB) $(LD_CXX_LIBS) $(LD_C_LIBS) -ljwmalloc

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)/*

