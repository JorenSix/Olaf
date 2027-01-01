#include "audio/decoder.h"
// Inputs for translate-c only. NetBSD visibility pragmas confuse the translator.
#ifdef __NetBSD__
#include <sys/cdefs.h>
#undef __BEGIN_DECLS
#undef __END_DECLS
#define __BEGIN_DECLS
#define __END_DECLS
#endif
#include <stdio.h>
#include <stdlib.h>
#include "olaf_config.h"
#include "olaf_db.h"
#include "olaf_runner.h"
#include "olaf_stream_processor.h"
#include "olaf_gabor.h"
#include "olaf_sven.h"
#include "pffft.h"
#include <errno.h>
#if defined(__linux__)
#include <sys/statfs.h>
#elif defined(__APPLE__)
#include <sys/statvfs.h>
#endif
#include <time.h>
#include "olaf_diagnostics.h"
#ifdef OLAF_TEST_BINDINGS
#include "olaf_reader.h"
#include "olaf_config_parity.h"
#endif
