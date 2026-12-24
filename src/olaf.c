/** @file olaf.c
 * @brief Standalone C command-line entry point for raw audio.
 *
 * @mainpage Olaf C API
 *
 * @section processing Processing a recording
 * The desktop CLI decodes files. The core accepts mono float PCM at the
 * configured sample rate. Each hop advances by Olaf_Config::audioStepSize
 * samples. Multiply a hop index by the hop size and divide by the sample rate
 * for seconds. A frequency bin indexes one band of a spectrum.
 *
 * 1. Create settings with @ref olaf_config_default. Choose the extraction
 *    settings before building the index and reuse them for queries.
 * 2. Create an @ref olaf_runner_new runner for the required mode. Use
 *    @ref olaf_stream_processor_new for each recording in the FFT pipeline.
 * 3. Register a callback with @ref olaf_stream_processor_set_result_callback
 *    for query results. Check @ref olaf_stream_processor_run before accepting
 *    output. Discard partial writes on failure.
 * 4. Release the processor with @ref olaf_stream_processor_destroy, then call
 *    @ref olaf_runner_destroy and finally @ref olaf_config_destroy.
 *
 * @section ownership Ownership and errors
 * Keep borrowed configurations, buffers and callback contexts alive while in
 * use. Copy borrowed results before their documented expiry. Check pointer
 * results for NULL and follow the failure contract of the individual function.
 * Pair each successful allocation with its matching destroy function.
 * The feature reader is an exception: the caller supplies and frees its storage.
 *
 * @section interfaces Other entry points
 * - @ref olaf_features.h extracts FFT peaks and fingerprints from spectral frames.
 * - @ref olaf_spectral_frontend.h produces FFT or log-frequency spectra.
 * - @ref olaf_gabor.h processes recordings with the desktop Gabor strategies.
 * - @ref olaf_db.h and @ref olaf_fp_matcher.h cover storage and matching.
 *
 * <a href="../html/c-api.html">C example</a> ·
 * <a href="../index.html">Demos</a> ·
 * <a href="../html/README.html">Guides</a> ·
 * <a href="../html/cli.html">Desktop CLI</a> ·
 * <a href="../html/olaf-v4.html">Algorithms</a>
 */

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <stdbool.h>

#include "olaf_stream_processor.h"
#include "olaf_runner.h"
#include "olaf_config.h"
#include "olaf_db.h"
#include "olaf_fp_db_writer_cache.h"

/** @brief Prints usage information and exits the program.
 *  @param message The error message to display before usage text.
 */
void olaf_print_help(const char* message){
	fprintf(stderr,"%s",message);
	fprintf(stderr,"\tolaf_c [query audio.raw audio.wav | print audio.raw audio.wav |store [raw_audio.raw audio.wav]... | stats | name_to_id file_name.mp3 | delete raw_audio.raw audio.wav ]\n");
	exit(-10);
}

/** @brief Prints database statistics and exits the program.
 *  @return Does not return; calls exit(0).
 */
int olaf_stats(void){
	//print database statistics and exit
	Olaf_Config* config = olaf_config_default();
	if(config == NULL){ perror("Olaf configuration"); exit(EXIT_FAILURE); }
	Olaf_DB* db = olaf_db_new(config->dbFolder,true);
	olaf_db_stats(db,config->verbose);
	olaf_db_destroy(db);
	olaf_config_destroy(config);
	exit(0);
	return 0;
}

/** @brief Checks if fingerprints exist in the database for given audio files.
 *  @param argc The argument count.
 *  @param argv The argument vector.
 *  @return Does not return; calls exit(0).
 */
int olaf_has(int argc, const char* argv[]){
	Olaf_Config* config = olaf_config_default();
	if(config == NULL){ perror("Olaf configuration"); exit(EXIT_FAILURE); }
	Olaf_DB* db = olaf_db_new(config->dbFolder,true);

	printf("audio file path; internal identifier; duration (s); fingerprints (#)\n");
	for(int arg_index = 2 ; arg_index < argc ; arg_index++){
		const char* orig_path = argv[arg_index];
		uint32_t audio_id = olaf_db_identifier_id(orig_path,strlen(orig_path));
		if(olaf_db_has_meta_data(db,&audio_id)){
			Olaf_Resource_Metadata e;
			olaf_db_find_meta_data(db,&audio_id,&e);
			printf("%s;%u;%.3f;%ld\n",orig_path,audio_id,e.duration,e.fingerprints);
		}else{
			printf("%s;;;\n",orig_path);
		}
	}
	olaf_db_destroy(db);
	olaf_config_destroy(config);
	exit(0);
	return 0;
}

/** @brief Stores cached fingerprints from CSV files to the database.
 *  @param argc The argument count.
 *  @param argv The argument vector.
 *  @return Does not return; calls exit(0).
 */
int olaf_store_cached(int argc, const char* argv[]){
	Olaf_Config* config = olaf_config_default();
	if(config == NULL){ perror("Olaf configuration"); exit(EXIT_FAILURE); }
	Olaf_DB* db = olaf_db_new(config->dbFolder,false);

	for(int arg_index = 2 ; arg_index < argc ; arg_index++){
		const char* csv_filename = argv[arg_index];
		Olaf_FP_DB_Writer_Cache * cache_writer  = olaf_fp_db_writer_cache_new(db,config,csv_filename);
		olaf_fp_db_writer_cache_store(cache_writer);
		olaf_fp_db_writer_cache_destroy(cache_writer);
	}
	olaf_db_destroy(db);
	olaf_config_destroy(config);
	exit(0);
	return 0;
}

/** @brief Main entry point for the Olaf command-line application.
 *  @param argc The argument count.
 *  @param argv The argument vector.
 *  @return 0 on success, non-zero on failure.
 */
int main(int argc, const char* argv[]){

	if(argc < 2){
		olaf_print_help("No filename given\n");
	}

	#ifdef mem
		fprintf(stderr,"Info: using the mem configuration\n");
		Olaf_Config* config = olaf_config_mem();
	#else
		Olaf_Config* config = olaf_config_default();
	#endif
	if(config == NULL){ perror("Olaf configuration"); return EXIT_FAILURE; }

	const char* command = argv[1];
	int runner_mode = OLAF_RUNNER_MODE_QUERY; 
	
	if(strcmp(command,"store") == 0){
		runner_mode = OLAF_RUNNER_MODE_STORE;
	} else if(strcmp(command,"query") == 0){
		runner_mode = OLAF_RUNNER_MODE_QUERY;
	} else if(strcmp(command,"delete") == 0){
		runner_mode = OLAF_RUNNER_MODE_DELETE;
	} else if(strcmp(command,"print") == 0){
		runner_mode = OLAF_RUNNER_MODE_PRINT;
	} else if(strcmp(command,"name_to_id") == 0){
		if(argc < 3) olaf_print_help("No file name given\n");
		//print the on-disk numeric id and exit
		printf("%u\n",olaf_db_identifier_id(argv[2],strlen(argv[2])));
		olaf_config_destroy(config);
		exit(0);
		return 0;
	} else if(strcmp(command,"stats") == 0){
		olaf_stats();
	} else if(strcmp(command,"has") == 0){
		olaf_has(argc,argv);
	} else if(strcmp(command,"store_cached") == 0){
		olaf_store_cached(argc,argv);
	} else {
		fprintf(stderr,"%s Unknown command: \n",command);
		olaf_print_help("Unknown command\n");
	}

	if(runner_mode == OLAF_RUNNER_MODE_QUERY && argc == 2){
		config->printResultEvery = 3;
		config->keepMatchesFor = 10;
	}
	Olaf_Runner * runner = olaf_runner_new(runner_mode, config, NULL, NULL);
	if(runner == NULL){ perror("Olaf runner"); olaf_config_destroy(config); return EXIT_FAILURE; }

	if(runner_mode == OLAF_RUNNER_MODE_QUERY && argc == 2){
		//read audio samples from standard input
		fprintf(stderr,"Start listening for incoming raw audio samples piped in over STDIN.\n");
		Olaf_Stream_Processor* processor = olaf_stream_processor_new(runner,NULL,"stdin");
		if(processor == NULL){
			perror("Olaf stream processor");
			olaf_runner_destroy(runner);
			olaf_config_destroy(config);
			return EXIT_FAILURE;
		}
		bool ok = olaf_stream_processor_run(processor);
		olaf_stream_processor_destroy(processor);
		if (!ok) goto read_failed;
	}else{
		if(argc % 2 == 1 ){
			fprintf(stderr,"Error: You need to provide converted raw audio and the original file name, for example:\n\tolaf query audio.raw original_filename.mp3\n");
			olaf_runner_destroy(runner);
			olaf_config_destroy(config);
			exit(-3);
		}
		//for each audio file
		for(int arg_index = 2 ; arg_index + 1 < argc ; arg_index+=2){
			const char* raw_path =  argv[arg_index];
			const char* orig_path = argv[arg_index + 1];
			Olaf_Stream_Processor* processor = olaf_stream_processor_new(runner,raw_path,orig_path);
			if(processor == NULL){
				perror("Olaf stream processor");
				olaf_runner_destroy(runner);
				olaf_config_destroy(config);
				return EXIT_FAILURE;
			}
			bool ok = olaf_stream_processor_run(processor);
			olaf_stream_processor_destroy(processor);
			if (!ok) goto read_failed;
		}
	}

	olaf_runner_destroy(runner);
	olaf_config_destroy(config);

	return 0;

read_failed:
	fprintf(stderr, "Error reading FFT features\n");
#ifndef mem
	if (runner->db) olaf_db_abort(runner->db);
	runner->db = NULL;
#endif
	olaf_runner_destroy(runner);
	olaf_config_destroy(config);
	return EXIT_FAILURE;
}
