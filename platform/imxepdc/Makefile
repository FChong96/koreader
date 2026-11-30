CC ?= cc
PKG_CONFIG ?= pkg-config
BUILD_DIR ?= build
DRM_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags libdrm)
DRM_LIBS ?= $(shell $(PKG_CONFIG) --libs libdrm)

$(BUILD_DIR)/libimxepdc.so: epdc.c
	mkdir -p $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -O2 -Wall -Wextra -fPIC -shared $(DRM_CFLAGS) $< $(LDFLAGS) $(DRM_LIBS) -o $@
