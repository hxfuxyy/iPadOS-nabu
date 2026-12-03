SDKROOT ?= $(shell xcrun --sdk iphoneos --show-sdk-path)
TARGET ?= arm64-apple-ios16.5
CLANG ?= clang
CFLAGS += -std=c11 -Wall -Wextra -Werror

.PHONY: check
check:
	$(CLANG) -target $(TARGET) -isysroot "$(SDKROOT)" $(CPPFLAGS) $(CFLAGS) -fsyntax-only HakiosVenusDecoder.c
