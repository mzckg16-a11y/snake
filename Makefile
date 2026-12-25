 include $(PSL1GHT)/ppu_rules

.RECIPEPREFIX := >

TARGET    := snake
TITLE     := Snake
APPID     := SNAKE0001
CONTENTID := UP0001-$(APPID)_00-0000000000000000
BUILDDIR  := $(CURDIR)/build
CFLAGS    := -O2 -Wall $(MACHDEP) $(LIBPSL1GHT_INC)
LDFLAGS   := $(MACHDEP) $(LIBPSL1GHT_LIB)
LIBS      := -lrsx -lgcm_sys -lio -lsysutil -lrt -llv2 -lm

all: $(BUILDDIR) $(TARGET).pkg

$(BUILDDIR):
> mkdir -p $@

main.o: main.c
> sed 's/rsxInit(&ctx, /ctx = rsxInit(/' main.c > fixed.c
> $(CC) $(CFLAGS) -c fixed.c -o $@

$(TARGET).elf: main.o
> $(CC) $^ $(LDFLAGS) $(LIBS) -o $@
