// Olaf: Overly Lightweight Acoustic Fingerprinting
// Copyright (C) 2019-2025  Joren Six

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.

// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.


/**
 * @file olaf_reader_stream.c
 *
 * @brief Reads raw mono float PCM from a stream in fresh or overlapping blocks.
 */

#include <stdlib.h>
#include <stdio.h>
//#include <signal.h> //signal not supported by wasm

#include "olaf_config.h"
#include "olaf_config_internal.h"
#include "olaf_reader.h"

/** Reader state: configuration, input file and read position. */
/** @cond INTERNAL */
struct Olaf_Reader{
	Olaf_Config* config; /**< The Olaf configuration */

	FILE* audio_file; /**< The file currently being read */

	size_t total_samples_read; /**< Total number of audio samples read so far */

	bool failed;
    bool end_of_file_reached; /**< Per-reader EOF flag (was a process-global, unsafe under threads) */
};
/** @endcond */

//void olaf_reader_trap(int signal){
//	if(signal == SIGINT){
//		end_of_file_reached = true;
//	}
//}

Olaf_Reader * olaf_reader_new(Olaf_Config * config,const char * source){

	if(!olaf_config_check(olaf_config_audio_error(config))) return NULL;

	Olaf_Reader *reader = (Olaf_Reader *) malloc(sizeof(Olaf_Reader));
	if(reader == NULL){ errno = ENOMEM; return NULL; }
	reader->config = config;
	reader->total_samples_read = 0;
	reader->end_of_file_reached = false;

	reader->failed = false;
    reader->audio_file = NULL;
    if (config->pcmRead) return reader;
    FILE* file = NULL;
	if(source == NULL){
		file = freopen(NULL, "rb", stdin);
	}else{
		file = fopen(source,"rb");  // r for read, b for binary
	}
	if(file == NULL){
		int error = errno;
		fprintf(stderr,"Audio file %s not found or unreadable.\n",source ? source : "stdin");
		free(reader);
		errno = error;
		return NULL;
	}

	reader->audio_file = file;

	return reader;
}

size_t olaf_reader_read_samples(Olaf_Reader *reader, float *samples){
	if (reader->config->pcmRead) {
        int hop = reader->config->audioStepSize;
        int n = reader->config->pcmRead(reader->config->pcmContext, samples, hop);
        reader->failed = n < 0 || n > hop;
        reader->end_of_file_reached = n < hop;
        if (reader->failed) return 0;
        reader->total_samples_read += n;
        return n;
    }
    size_t n = fread(samples, reader->config->bytesPerAudioSample,
	                 reader->config->audioStepSize, reader->audio_file);
	if(ferror(reader->audio_file)) {
		fprintf(stderr,"Error while reading audio file\n");
		reader->end_of_file_reached = true;
	}
	if(feof(reader->audio_file)) reader->end_of_file_reached = true;
	reader->total_samples_read += n;
	return n;
}

size_t olaf_reader_read(Olaf_Reader *reader, float *audio_block){
	size_t hop = reader->config->audioStepSize;
	size_t overlap = reader->config->audioBlockSize - hop;
	memmove(audio_block, audio_block + hop, overlap * sizeof(float));
	size_t n = olaf_reader_read_samples(reader, audio_block + overlap);
	memset(audio_block + overlap + n, 0, (hop - n) * sizeof(float));
	return n;
}

bool olaf_reader_failed(Olaf_Reader *reader){
	return reader->failed || (reader->audio_file && ferror(reader->audio_file));
}

size_t olaf_reader_total_samples_read(Olaf_Reader * reader){
	return reader->total_samples_read;
}

void olaf_reader_destroy(Olaf_Reader *  reader){
	if(reader == NULL) return;

	if(!reader->end_of_file_reached){
		fprintf(stderr, "Warning: not reached end of file\n");
	}

	// after reading, close the file
	if (reader->audio_file) fclose(reader->audio_file);
	free(reader);
}
