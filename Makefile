#---------------------------------------------------------------------------------
# KaiMods: a mod manager for kaiHEN on Switch 2 (libounce).
# Build in the devkit image, from this folder:
#   docker run --rm -v "$PWD:/w" -w /w ounce-devkit make
# PC tests and screen previews (tests/Dockerfile):
#   docker run --rm -v "$PWD:/w" -w /w/tests kaimods-host make
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
DEVKITPRO := /opt/devkitpro
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules

TARGET		:=	KaiMods
BUILD		:=	build
# usb/: USB drives (libusbhsfs's file systems over Switch 2's usb:hs, from KaiVideo USB, with writes for FAT32 and
# exFAT). GPLv2+ with its NTFS and EXT code: so is KaiMods (README).
USB_SOURCES	:=	usb/source usb/source/fatfs usb/source/ntfs-3g usb/source/lwext4
SOURCES		:=	source $(USB_SOURCES)
DATA		:=	data
INCLUDES	:=	source third_party usb/include
ROMFS		:=	romfs
APP_TITLE	:=	KaiMods
APP_AUTHOR	:=	kaiHEN mod manager
APP_VERSION	:=	1.0.1
ICON		:=	icon.jpg

ARCH	:=	$(SWITCH2_CPU) -mtp=soft -fPIE

CFLAGS	:=	-g -Wall -Wextra -Wno-format-truncation -O2 -ffunction-sections -fstack-protector-strong -fwrapv \
			$(ARCH) $(DEFINES)
CFLAGS	+=	$(INCLUDE) -D__SWITCH__ -DKAIMODS_VERSION=\"$(APP_VERSION)\" -DCURL_STATICLIB -DLIBARCHIVE_STATIC -DKAIMODS_WEBP
# GPU=1 (the default): drawn with OpenGL ES (gfx_gl.c, from KaiPlayer), or with the CPU (gfx.c) if the GPU
# doesn't start (gfx_both.c). GPU=0: the CPU only.
GPU	?=	1
ifeq ($(GPU),1)
CFLAGS	+=	-DKAIMODS_GPU
endif

CXXFLAGS	:= $(CFLAGS) -fno-rtti -fno-exceptions
ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-specs=$(DEVKITPRO)/libounce/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) -Wl,--gc-sections

LIBS	:=	-lwebp -larchive -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lzstd -llz4 -llzma -lbz2 -lexpat -lz \
			-lntfs-3g -llwext4 -lnx -lm
ifeq ($(GPU),1)
LIBS	:=	-lEGL $(LIBS)
endif

LIBDIRS	:=	$(PORTLIBS) $(LIBNX)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
# The USB code is compiled as libusbhsfs is (its GPL build: NTFS and EXT too).
export USB_OFILES	:=	$(foreach dir,$(USB_SOURCES),$(patsubst %.c,%.o,$(notdir $(wildcard $(dir)/*.c))))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

export LD	:=	$(CC)
export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES))
export OFILES_SRC	:=	$(CFILES:.c=.o)
export OFILES 	:=	$(OFILES_BIN) $(OFILES_SRC)
export HFILES_BIN	:=	$(addsuffix .h,$(subst .,_,$(BINFILES)))
export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_ICON	:=	$(TOPDIR)/$(ICON)
export NROFLAGS	+=	--icon=$(APP_ICON) --nacp=$(CURDIR)/$(TARGET).nacp --romfsdir=$(CURDIR)/$(ROMFS)

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf

else

DEPENDS	:=	$(OFILES:.o=.d)

all	:	$(OUTPUT).nro
$(OUTPUT).nro	:	$(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf	:	$(OFILES)
$(OFILES_SRC)	:	$(HFILES_BIN)
# -fno-strict-aliasing: libusbhsfs reads its structures through other pointer types.
$(USB_OFILES)	:	CFLAGS	+=	-D_GNU_SOURCE -DGPL_BUILD -DDEBUG -fno-strict-aliasing -I$(TOPDIR)/usb/source

%.ttf.o	%_ttf.h :	%.ttf
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

endif
