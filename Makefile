
TARGET := mospi

BUILD_DIR := build
SRC_DIRS := src

SRCS := $(shell find $(SRC_DIRS) -name '*.cpp' -or -name '*.c')

OBJS := $(SRCS:%=$(BUILD_DIR)/%.o)
DEPS := $(OBJS:.o=.d)

PROJ_INCLUDE_DIRS := src

EXT_INCLUDE_DIRS := /usr/include/libdrm /usr/include/GLES2
EXT_LIBS := drm gbm EGL GLESv2

INCLUDE_DIRS := $(PROJ_INCLUDE_DIRS) $(EXT_INCLUDE_DIRS)
INCLUDE_CFLAGS := $(addprefix -I,$(INCLUDE_DIRS))

LIB_LDFLAGS := $(addprefix -l,$(EXT_LIBS))

CPPFLAGS := $(INCLUDE_CFLAGS) -MMD -MP -g -Wall -Werror
LDFLAGS := $(LIB_LDFLAGS)

$(BUILD_DIR)/$(TARGET): $(OBJS)
	$(CXX) $(OBJS) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%.c.o: %.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.cpp.o: %.cpp
	mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) -c $< -o $@


.PHONY: clean

clean:
	rm -r $(BUILD_DIR)


-include $(DEPS)


#gcc -o triangle_rpi4 triangle_rpi4.c -ldrm -lgbm -lEGL -lGLESv2 -I/usr/include/libdrm -I/usr/include/GLES2

