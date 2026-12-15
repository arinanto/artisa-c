# Top-level convenience wrapper.  Each target is a thin shell over the thing it
# names; nothing here is required to use the toolchain (see README.md).
#
#   make         build qbe, then cproc configured for artisa-unknown-elf
#   make check   qbe tests, cproc tests, and count.c end to end on the VM
#   make clean   clean both submodules (config.h/config.mk stay)

QBE_DIR = qbe
CPROC_DIR = cproc
TARGET = artisa-unknown-elf

# The VM is a sibling of this repository, not part of it.
ARTVM ?= $(CURDIR)/../artvm/target/release/artvm
export ARTVM

.PHONY: all qbe cproc check clean

all: cproc

qbe:
	$(MAKE) -C $(QBE_DIR)

# cproc's config.h is gitignored, so a fresh submodule has none, and `make`
# alone would generate one for the host target.  Reconfigure only when the one
# there is missing, for another target, or pointing at another qbe -- that also
# keeps a plain `make` from touching config.h and rebuilding driver.o.
cproc: qbe
	@grep -q 'target\[\][^"]*"$(TARGET)"' $(CPROC_DIR)/config.h 2>/dev/null && \
	 grep -q '$(CURDIR)/$(QBE_DIR)/qbe' $(CPROC_DIR)/config.h 2>/dev/null || \
	 (cd $(CPROC_DIR) && ./configure --target=$(TARGET) \
		--with-qbe=$(CURDIR)/$(QBE_DIR)/qbe)
	$(MAKE) -C $(CPROC_DIR)

check: all
	@echo "== qbe-tests"
	@cd qbe-tests && ./dt.py
	@echo "== cproc runtests"
	@cd $(CPROC_DIR) && CCQBE=./cproc-qbe ./runtests
	@echo "== cproc-tests/count"
	@out=`./cproc-tests/build.sh count`; \
	if [ "$$out" = 55 ]; then echo "PASS count.c"; \
	else echo "FAIL count.c: expected 55, got '$$out'"; exit 1; fi
	@out=`./cproc-tests/build.sh hello`; \
	if [ "$$out" = "hello, ROM" ]; then echo "PASS hello.c"; \
	else echo "FAIL hello.c: expected 'hello, ROM', got '$$out'"; exit 1; fi
	@out=`./cproc-tests/build.sh globals | tr '\n' '|'`; \
	if [ "$$out" = "8|42|7|" ]; then echo "PASS globals.c"; \
	else echo "FAIL globals.c: got '$$out'"; exit 1; fi
	@out=`./cproc-tests/build.sh ptrs | tr '\n' '|'`; \
	if [ "$$out" = "42|ok|5|" ]; then echo "PASS ptrs.c"; \
	else echo "FAIL ptrs.c: got '$$out'"; exit 1; fi
	@out=`./cproc-tests/build.sh demo | tr '\n' '|'`; \
	if [ "$$out" = "artisa speaks C|46 15|10 610 one|201|" ]; then echo "PASS demo.c"; \
	else echo "FAIL demo.c: got '$$out'"; exit 1; fi
	@out=`./cproc-tests/build.sh float | tr '\n' '|'`; \
	if [ "$$out" = "8 8 1|110 25 15 20 22 37|0 1 0 0 0 0 1 1 1|4000000000 125 250 375 2 19 0 1 4|" ]; then echo "PASS float.c"; \
	else echo "FAIL float.c: got '$$out'"; exit 1; fi
	@out=`./cproc-tests/build.sh malloc`; \
	if [ "$$out" = "ok" ]; then echo "PASS malloc.c"; \
	else echo "FAIL malloc.c: got '$$out'"; exit 1; fi

clean:
	cd $(QBE_DIR) && $(MAKE) clean
	cd $(CPROC_DIR) && $(MAKE) clean
