CC ?= cc
CFLAGS ?= -O3 -g
BASE = -std=c17 -Wall -Wextra -Wpedantic -Iinclude -pthread
PYTHON ?= python3
export PYTHONUTF8 = 1
export PYTHONDONTWRITEBYTECODE = 1
CORE = src/hayate.c src/io.c src/practical.c src/spans.c swift/swift.c balanced/balanced.c precision/precision.c tags/tags.c
HEADER = src/pages.h src/modes.h src/utf8.h src/spans.h src/practical.h include/hayate.h swift/swift.h swift/table.h balanced/balanced.h balanced/table.h tags/tags.h precision/internal.h precision/precision.h
IPA = vendor/ipadic
DICT = build/hayate.hyd
.PHONY: all mini test clean check bench deb sanitize tsan fuzz profile perf
all: build/hayate build/libhayate.so $(DICT)
build:
	mkdir -p $@
build/ipa.tsv: tools/ipadic.py $(wildcard $(IPA)/*.csv) | build
	$(PYTHON) $< $(IPA) > $@.tmp && mv $@.tmp $@
build/mini.tsv: dict/generate.py $(wildcard dict/*.txt) | build
	$(PYTHON) dict/generate.py > $@.tmp && mv $@.tmp $@
$(DICT): tools/hayate-dict build/ipa.tsv $(IPA)/matrix.def $(IPA)/unk.def
	$(PYTHON) $< --ipa $(IPA) -o $@ build/ipa.tsv
build/sorted.hyd: tools/hayate-dict build/ipa.tsv $(IPA)/matrix.def $(IPA)/unk.def
	$(PYTHON) $< --sorted --ipa $(IPA) -o $@ build/ipa.tsv
build/mini.hyd: tools/hayate-dict build/mini.tsv
	$(PYTHON) $< -o $@ build/mini.tsv
mini: build/hayate build/libhayate.so build/mini.hyd
build/hayate: $(CORE) src/cli.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) $(CPPFLAGS) $(CORE) src/cli.c $(LDFLAGS) -o $@
build/libhayate.so: $(CORE) $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) $(CPPFLAGS) -fPIC -shared $(CORE) $(LDFLAGS) -o $@
clean:
	rm -rf build
build/speed: $(CORE) bench/speed.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) $(CPPFLAGS) $(CORE) bench/speed.c $(LDFLAGS) -o $@
build/merged: $(CORE) bench/speed.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -DHY_MERGE $(CORE) bench/speed.c $(LDFLAGS) -o $@
MECAB_LIBS ?= -lmecab
build/compare: $(CORE) bench/speed.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) $(MECAB_FLAGS) -DWITH_MECAB $(CORE) bench/speed.c $(LDFLAGS) $(MECAB_LIBS) -o $@
build/all.hyd: tools/hayate-dict build/ipa.tsv $(IPA)/matrix.def $(IPA)/unk.def
	$(PYTHON) $< --keep-all --ipa $(IPA) -o $@ build/ipa.tsv
build/linked: $(CORE) bench/speed.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -DHY_LINKED $(CORE) bench/speed.c $(LDFLAGS) -o $@
bench: all build/speed
	$(PYTHON) bench/prepare.py
	$(PYTHON) bench/run.py
profile: all
	$(PYTHON) bench/prepare.py
	$(CC) $(BASE) -O3 -pg -g -fno-inline -fno-ipa-sra -fno-ipa-cp $(CORE) bench/speed.c -o build/prof
	cd build && ./prof hayate.hyd exact corpora/mixed9.txt 3000000 3 && gprof ./prof gmon.out > profile.txt
build/pmu: bench/pmu.c | build
	$(CC) $(BASE) -O2 $< -o $@
perf: build/speed $(DICT) build/pmu
	$(PYTHON) bench/prepare.py
	build/pmu
	perf stat -e cycles:u,instructions:u,branch-misses:u,cache-misses:u,L1-dcache-load-misses:u,LLC-load-misses:u,dTLB-load-misses:u build/speed $(DICT) exact build/corpora/mixed9.txt 4000000 7
build/test: $(CORE) tests/native.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -UNDEBUG -DCOUNT_ALLOCATIONS $(CORE) tests/native.c -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc -o $@
build/learned-test: $(CORE) tests/learned.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -UNDEBUG $(CORE) tests/learned.c -o $@
build/learned-scalar: $(CORE) tests/learned.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -UNDEBUG -DHY_SCALAR -DHP_SCALAR $(CORE) tests/learned.c -o $@
build/tag-parity: tests/tag_parity.c tags/tags.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -UNDEBUG $< -o $@
test check: all mini build/test build/learned-test build/learned-scalar build/tag-parity
	build/tag-parity
	build/learned-test 10000
	build/learned-scalar 2000
	$(PYTHON) bench/race/check.py
	PYTHONPATH=python $(PYTHON) tests/test_learned.py
	PYTHONPATH=python $(PYTHON) tests/test_practical.py
	PYTHONPATH=python $(PYTHON) tests/test_preload.py
	build/test $(DICT) 10000
	PYTHONPATH=python $(PYTHON) tests/test_api.py
	PYTHONPATH=python $(PYTHON) tests/differential.py
fuzz: build/test build/learned-test $(DICT)
	build/learned-test 100000
	build/test $(DICT) 100000
SANFLAGS = -g -O1 -fno-omit-frame-pointer -fno-pie -no-pie
ASAN_OPTIONS ?= detect_leaks=1:halt_on_error=1
sanitize: $(DICT)
	$(CC) $(BASE) $(SANFLAGS) -fsanitize=address,undefined tests/tag_parity.c -o build/tag-asan
	ASAN_OPTIONS=$(ASAN_OPTIONS) UBSAN_OPTIONS=halt_on_error=1 build/tag-asan
	$(CC) $(BASE) $(SANFLAGS) -fsanitize=address,undefined $(CORE) tests/native.c -o build/sanitize
	ASAN_OPTIONS=$(ASAN_OPTIONS) UBSAN_OPTIONS=halt_on_error=1 build/sanitize $(DICT) 30000
	$(CC) $(BASE) $(SANFLAGS) -fsanitize=address,undefined $(CORE) tests/learned.c -o build/learned-asan
	ASAN_OPTIONS=$(ASAN_OPTIONS) UBSAN_OPTIONS=halt_on_error=1 build/learned-asan 20000
tsan: $(DICT)
	$(CC) $(BASE) $(SANFLAGS) -fsanitize=thread $(CORE) tests/native.c -o build/tsan
	TSAN_OPTIONS=halt_on_error=1 build/tsan $(DICT) 1000
	$(CC) $(BASE) $(SANFLAGS) -fsanitize=thread $(CORE) tests/learned.c -o build/learned-tsan
	TSAN_OPTIONS=halt_on_error=1 build/learned-tsan 5000
.PHONY: memcheck variants
memcheck: build/test build/learned-test $(DICT)
	valgrind --leak-check=full --errors-for-leak-kinds=all --error-exitcode=2 build/learned-test 100
	valgrind --leak-check=full --errors-for-leak-kinds=all --error-exitcode=2 build/test $(DICT) 500
variants: all mini build/speed build/linked build/merged build/all.hyd build/sorted.hyd
	$(PYTHON) bench/prepare.py
	$(PYTHON) bench/run.py --variants
build/hayate-compact: $(CORE) src/cli.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -DHY_MERGE $(CORE) src/cli.c $(LDFLAGS) -o $@
.PHONY: extra
extra: all build/speed build/merged
	$(PYTHON) bench/prepare.py
	$(PYTHON) bench/extra.py > build/extra.json
build/hayate-system: $(CORE) src/cli.c $(HEADER) | build
	$(CC) $(BASE) $(CFLAGS) -DHY_SYSTEM $(CORE) src/cli.c $(LDFLAGS) -o $@
deb: all build/hayate-system
	tools/build-deb.sh
build/bandwidth: bench/bandwidth.c | build
	$(CC) $(BASE) $(CFLAGS) $< -o $@


.PHONY: models-check fit
models-check: | build
	sha256sum -c models/SHA256SUMS
	$(PYTHON) -B tags/check.py models/tags.bin
	sh precision/check.sh models/refine.bin
fit: | build
	@test -n "$(KWDLC)" || { echo 'Use make fit KWDLC=/path/to/model/kwdlc'; exit 1; }
	tools/train-models.sh "$(KWDLC)"
