# Copied from projects/make and modified for emscripten
# To run, make sure emsdk is in your path (our sourced via their scripts)
# run `emmake make`

ifndef config
  config=release_32bit
endif

ifndef verbose
  SILENT = @
endif

ifeq ($(config),debug_32bit)
  liodas_config = debug_32bit
  liodas_try_config = debug_32bit

else ifeq ($(config),release_32bit)
  liodas_config = release_32bit
  liodas_try_config = release_32bit

else
  $(error "invalid configuration $(config)")
endif

PROJECTS := liodas liodas_try

.PHONY: all clean help $(PROJECTS) 

all: $(PROJECTS)

liodas:
ifneq (,$(liodas_config))
	@echo "==== Building liodas ($(liodas_config)) ===="
	@${MAKE} --no-print-directory -C . -f liodas.make config=$(liodas_config)
endif

liodas_try: liodas
ifneq (,$(liodas_try_config))
	@echo "==== Building liodas_try ($(liodas_try_config)) ===="
	@${MAKE} --no-print-directory -C . -f liodas_try.make config=$(liodas_try_config)
endif

clean:
	@${MAKE} --no-print-directory -C . -f liodas.make clean
	@${MAKE} --no-print-directory -C . -f liodas_try.make clean

help:
	@echo "Usage: make [config=name] [target]"
	@echo ""
	@echo "CONFIGURATIONS:"
	@echo "  release_32bit"
	@echo "  debug_32bit"
	@echo ""
	@echo "TARGETS:"
	@echo "   all (default)"
	@echo "   clean"
	@echo "   liodas"
	@echo "   liodas_try"
	@echo ""
