PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin

compile:
	zig build -Doptimize=fast -Dgabor=$(GABOR)

#Installs olaf on its default location
install:
	mkdir -p $(DESTDIR)$(BINDIR)
	install -m 755 zig-out/bin/olaf $(DESTDIR)$(BINDIR)/olaf

#removes the installed binary; the index and cache in ~/.olaf are kept
#(remove them with 'olaf clear' or by deleting ~/.olaf)
uninstall:
	rm -f $(DESTDIR)$(BINDIR)/olaf
	@echo "Kept ~/.olaf (database and cache); remove it yourself if no longer needed."

clean:
	rm -rf .zig-cache zig-out
	-rm -f *.o

#Cleans the temporary files
clean_core:
	-rm -f *.o
	-rm -f bin/*
	-rm -f olaf_cffi*


# Olaf includes vendored headers by name; see src/vendored/README.md.
INC = -Isrc -Isrc/vendored/lmdb -Isrc/vendored/pffft -Isrc/vendored/c-algorithms

#Compiles the default olaf version for use on traditional computers
# Only link the objects built by this recipe. The desktop, memory and
# test targets share a working directory but use different database backends.
COMMON_OBJECTS = pffft.o hash-table.o queue.o olaf_deque.o olaf_max_filter_perceptual_van_herk.o \
    olaf.o olaf_fp_file_writer.o olaf_db_id.o olaf_fp_db_writer_cache.o olaf_runner.o \
    olaf_stream_processor.o olaf_ep_extractor.o olaf_fp_extractor.o olaf_reader_stream.o \
    olaf_fp_matcher.o olaf_config.o
DESKTOP_OBJECTS = $(COMMON_OBJECTS) midl.o mdb.o olaf_db.o olaf_fp_db_writer.o
MEM_OBJECTS = $(COMMON_OBJECTS) olaf_db_mem.o olaf_fp_db_writer_mem.o
TEST_OBJECTS = olaf_config.o olaf_reader_stream.o queue.o olaf_deque.o olaf_max_filter_naive.o \
    olaf_tests.o midl.o mdb.o olaf_db.o

GABOR ?= true
ifeq ($(GABOR),true)
GABOR_OBJECTS = $(notdir $(patsubst %.c,%.o,$(wildcard src/vendored/gbr/src/*.c))) \
    olaf_spectral_frontend.o olaf_log_peaks.o olaf_geometry.o olaf_gabor.o olaf_diagnostics.o
GABOR_FLAGS = -DOLAF_GABOR
GABOR_BUILD = gcc -c -O2 -fPIC -std=gnu11 $(INC) -Isrc/vendored/gbr/src -DOLAF_GABOR src/vendored/gbr/src/*.c src/olaf_spectral_frontend.c src/olaf_log_peaks.c src/olaf_geometry.c src/olaf_gabor.c src/olaf_diagnostics.c
endif
compile_core:
	$(GABOR_BUILD)
	gcc -c $(INC) src/vendored/pffft/pffft.c 					-W -Wall -std=gnu11 -pedantic -O2 #pfft needs M_PI and other constants not in the ANSI c standard
	gcc -c $(INC) src/vendored/lmdb/midl.c 					-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/lmdb/mdb.c 					-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/hash-table.c     		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/queue.c  		   		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_deque.c  	   		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_max_filter_perceptual_van_herk.c	-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf.c 					-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_file_writer.c 	-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db.c 				-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db_id.c 			-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer.c 		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer_cache.c -W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	gcc -c $(INC) src/olaf_ep_extractor.c 		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_extractor.c 		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_reader_stream.c 	-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) $(GABOR_FLAGS) src/olaf_runner.c 			-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) $(GABOR_FLAGS) src/olaf_stream_processor.c 	-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_matcher.c 		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_config.c 			-W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	mkdir -p bin
	gcc -o bin/olaf_core $(DESKTOP_OBJECTS) $(GABOR_OBJECTS) 			-lc -lm -ffast-math -pthread


	

ifeq ($(shell uname -s),Darwin)
LIBOLAF_INSTALL_NAME = -Wl,-install_name,@rpath/libolaf.so
endif
lib:
	$(GABOR_BUILD)
	gcc -c $(INC) src/vendored/pffft/pffft.c 					-W -Wall -fPIC -std=gnu11 -pedantic -O2 #pfft needs M_PI and other constants not in the ANSI c standard
	gcc -c $(INC) src/vendored/lmdb/midl.c 					-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/lmdb/mdb.c 					-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/hash-table.c     		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/queue.c  		   		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_deque.c  	   		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_max_filter_perceptual_van_herk.c	-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf.c 					-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_file_writer.c 	-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db.c 				-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db_id.c 			-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer.c 		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer_cache.c -W -Wall -fPIC -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	gcc -c $(INC) src/olaf_ep_extractor.c 		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_extractor.c 		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_reader_stream.c 	-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) $(GABOR_FLAGS) src/olaf_runner.c 			-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) $(GABOR_FLAGS) src/olaf_stream_processor.c 	-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_matcher.c 		-W -Wall -fPIC -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_config.c 			-W -Wall -fPIC -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	gcc -c $(INC) src/olaf_fft.c 				-W -Wall -fPIC -std=c11 -pedantic -O2
	mkdir -p bin
	gcc -o bin/libolaf.so $(DESKTOP_OBJECTS) olaf_fft.o $(GABOR_OBJECTS) $(LIBOLAF_INSTALL_NAME) -lc -lm -fPIC -ffast-math -pthread -shared

#A compilation with support for profiling
compile_gprof:
	gcc -c $(INC) src/vendored/pffft/pffft.c 					-pg -W -Wall -std=gnu11 -pedantic -O2 #pfft needs M_PI and other constants not in the ANSI c standard
	gcc -c $(INC) src/vendored/lmdb/midl.c 					-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/lmdb/mdb.c 					-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/hash-table.c     		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/queue.c  		   		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_deque.c  	   		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_max_filter_perceptual_van_herk.c	-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf.c 					-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_file_writer.c 	-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db.c 				-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db_id.c 			-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer.c 		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer_cache.c -pg -W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	gcc -c $(INC) src/olaf_ep_extractor.c 		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_extractor.c 		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_reader_stream.c 	-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_runner.c 			-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_stream_processor.c 	-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_matcher.c 		-pg -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_config.c 			-pg -W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	mkdir -p bin
	gcc -o bin/olaf_core $(DESKTOP_OBJECTS) 			-pg -lc -lm -ffast-math -pthread

#The memory database version is equal to the embedded version
#pass the -D to load the correct 
mem:
	gcc -c $(INC) src/vendored/pffft/pffft.c 					 -Dmem -W -Wall -std=gnu11 -pedantic -O2 #pfft needs M_PI and other constants not in the ANSI c standard
	gcc -c $(INC) src/vendored/c-algorithms/hash-table.c     	 	 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/queue.c  		   		 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_deque.c  	   		 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_max_filter_perceptual_van_herk.c  -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf.c 					 -Dmem -W -Wall -std=gnu11 -pedantic -O2
	gcc -c $(INC) src/olaf_db_mem.c 			 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db_id.c 			 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer_mem.c 	 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_file_writer.c 	 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_db_writer_cache.c -Dmem -W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	gcc -c $(INC) src/olaf_runner.c 			 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_stream_processor.c 	 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_ep_extractor.c 		 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_extractor.c 		 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_reader_stream.c		 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_fp_matcher.c 		 -Dmem -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_config.c 			 -Dmem -W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	mkdir -p bin
	gcc -o bin/olaf_mem $(MEM_OBJECTS) 			-lc -lm -ffast-math

#Compiles the webassembly version (targets/wasm/js/olaf.wasm): it is similar to the mem version
web:
	zig build web



#Deletes the database, check your configuration for the database location
destroy_db:
	rm ~/.olaf/db/*



#Compile unit tests and run the unit tests
#The functional tests are run via `zig build test`, see readme
test:
	gcc -c $(INC) src/olaf_config.c -W -Wall -std=c11 -D_POSIX_C_SOURCE=200809L -pedantic -O2
	gcc -c $(INC) src/olaf_reader_stream.c -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/c-algorithms/queue.c  		   		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_deque.c  	   		-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_max_filter_naive.c -W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) support/test/olaf_tests.c	-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/lmdb/midl.c 					-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/vendored/lmdb/mdb.c 					-W -Wall -std=c11 -pedantic -O2
	gcc -c $(INC) src/olaf_db.c 			-W -Wall -std=c11 -pedantic -O2
	mkdir -p bin
	gcc -o bin/olaf_tests $(TEST_OBJECTS)		-lc -lm -ffast-math
	mkdir -p support/test/olaf_test_db
	- rm support/test/olaf_test_db/*
	./bin/olaf_tests

.PHONY: docs
docs:
	python3 docs/update_docs.py

zig_linux:
	zig build -Dtarget=x86_64-linux-gnu -Doptimize=fast

zig_mac_arm:
	zig build -Dtarget=aarch64-macos.11.0.0-none -Doptimize=fast

zig_mac_x86:
	zig build -Dtarget=x86_64-macos-gnu -Doptimize=fast

#Compile a windows exe using Zig
zig_win:
	zig build -Dtarget=x86_64-windows-gnu -Doptimize=fast

