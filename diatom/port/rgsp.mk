# Diatom's Anbernic RG SP port (port/rgsp.c), read by the Makefile for PORT=rgsp.
PKG_CONFIG ?= pkg-config
RGSP_PKGS := sdl2 egl glesv2 alsa
SRC += port/osdbar.c port/themefile.c port/rumble_evdev.c port/panelgamma.c port/hud.c
CFLAGS  += $(shell $(PKG_CONFIG) --cflags $(RGSP_PKGS))
LDFLAGS += $(shell $(PKG_CONFIG) --libs $(RGSP_PKGS)) -lm -ldl -lpthread
