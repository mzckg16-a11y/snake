include $(PSL1GHT)/ppu_rules

.RECIPEPREFIX := >

TARGET    := snake
TITLE     := Snake
APPID     := SNAKE0001
CONTENTID := UP0001-$(APPID)_00-0000000000000000
BUILDDIR  := $(CURDIR)/build
ICON0     := $(CURDIR)/ICON0.PNG
CFLAGS    := -O2 -Wall $(MACHDEP) $(LIBPSL1GHT_INC)
LDFLAGS   := $(MACHDEP) $(LIBPSL1GHT_LIB)
LIBS      := -lrsx -lgcm_sys -lio -lsysutil -laudio -lrt -llv2 -lm

all: $(BUILDDIR) $(TARGET).pkg

$(BUILDDIR):
> mkdir -p $@

main.o: main.c
> $(CC) $(CFLAGS) -c main.c -o $@

$(TARGET).elf: main.o
> $(CC) $^ $(LDFLAGS) $(LIBS) -o $@
