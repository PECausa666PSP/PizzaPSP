TARGET = PizzaPSP
OBJS = src/main.o src/renderer.o src/audio.o

CFLAGS = -O2 -G0 -Wall -std=gnu99
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LIBS = -lpspgum -lpspgu -lpspaudio -lm -lpspctrl -lpspdisplay -lpspge

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Pizzeria Low Poly

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
