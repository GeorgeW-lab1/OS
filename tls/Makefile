# Bare-metal, 32-bit BearSSL. No libc, OS clock, OS entropy or SIMD state.
CC ?= gcc
AR ?= ar
BEAR := ../third_party/bearssl-0.6
OBJDIR := build-i386
CFLAGS := -m32 -O2 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
    -DBR_USE_URANDOM=0 -DBR_USE_WIN32_RAND=0 -DBR_USE_UNIX_TIME=0 -DBR_USE_WIN32_TIME=0 \
    -DBR_RDRAND=0 -DBR_AES_X86NI=0 -DBR_SSE2=0 -DBR_POWER8=0 \
    -Ifreestanding -I$(BEAR)/inc -I$(BEAR)/src
BEARSRC := $(wildcard $(BEAR)/src/*/*.c)
BEAROBJ := $(patsubst $(BEAR)/src/%.c,$(OBJDIR)/%.o,$(BEARSRC))
.PHONY: all clean
all: libtls-i386.a
libtls-i386.a: $(BEAROBJ) $(OBJDIR)/tls_client.o $(OBJDIR)/hw_random.o $(OBJDIR)/wifi_station.o $(OBJDIR)/rtl8821ce_dma.o
	$(AR) rcs $@ $^
$(OBJDIR)/%.o: $(BEAR)/src/%.c $(wildcard $(BEAR)/inc/*.h $(BEAR)/src/*.h freestanding/*.h) Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
$(OBJDIR)/tls_client.o: tls_client.c tls_client.h http_framing.h trust_anchors.h $(wildcard $(BEAR)/inc/*.h freestanding/*.h) Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
$(OBJDIR)/hw_random.o: hw_random.c hw_random.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Wall -Wextra -c $< -o $@
$(OBJDIR)/wifi_station.o: ../wifi/native/station.c ../wifi/native/station.h $(wildcard $(BEAR)/inc/*.h freestanding/*.h) Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Wall -Wextra -c $< -o $@
$(OBJDIR)/rtl8821ce_dma.o: ../wifi/native/rtl8821ce_dma.c ../wifi/native/rtl8821ce_dma.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Wall -Wextra -c $< -o $@
clean:
	rm -rf $(OBJDIR) libtls-i386.a
