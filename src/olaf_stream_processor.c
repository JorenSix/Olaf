/**
 * @file olaf_stream_processor.c
 *
 * @brief Runs the extraction and matching pipeline on an audio stream.
 */

#include <time.h>
#include <libgen.h>
#include <inttypes.h>
#include <assert.h>

#include "pffft.h"

#include "olaf_stream_processor.h"
#include "olaf_runner.h"
#ifdef OLAF_GABOR
#include "olaf_spectral_frontend.h"
#else
#include "olaf_window.h"
#endif
#include "olaf_config.h"
#include "olaf_config_internal.h"
#include "olaf_fp_matcher_internal.h"
#include "olaf_reader.h"
#include "olaf_features.h"
#include "olaf_db.h"
#include "olaf_fp_matcher.h"
#include "olaf_fp_db_writer.h"
#include "olaf_fp_file_writer.h"

/** @cond INTERNAL */
struct Olaf_Stream_Processor{
#ifdef OLAF_GABOR
	Olaf_Spectral_Frontend *frontend;
#endif
	Olaf_Runner *runner; /**< Reference to the runner managing this processor */
	Olaf_Config *config; /**< Reference to the Olaf configuration */
	Olaf_Reader *reader; /**< Audio reader for the input stream */
	Olaf_Features *features;
	Olaf_Feature_Reader input;
	Olaf_FP_Matcher *fp_matcher;
	bool audio_eof;

	uint32_t audio_identifier; /**< Hash identifier for the audio file */
	const char* orig_path; /**< Original file path of the audio source */


	//Input audio samples
	float *audio_data; /**< Buffer holding input audio samples */

	//Stats captured at end of process(); accessible via accessors below.
	double last_audio_duration; /**< Total audio duration in seconds. */
	double last_cpu_time_used; /**< CPU time spent in process() in seconds. */
	size_t last_total_fingerprints; /**< Total fingerprints extracted/matched. */
	bool suppress_summary_print; /**< If true, skip the summary line on stderr. */
};
/** @endcond */


Olaf_Stream_Processor * olaf_stream_processor_new(Olaf_Runner * runner,const char* raw_path,const char* orig_path){

	if(!olaf_config_check(runner ? olaf_config_error(runner->config) : "runner must not be NULL")) return NULL;
	Olaf_Stream_Processor * processor = (Olaf_Stream_Processor *) calloc(1, sizeof(Olaf_Stream_Processor));
	if(processor == NULL){ errno = ENOMEM; return NULL; }

	processor->orig_path = orig_path;
	processor->audio_identifier = 0;
	if(orig_path!=NULL)
		processor->audio_identifier = olaf_db_identifier_id(orig_path,strlen(orig_path));

	processor->last_audio_duration = 0.0;
	processor->last_cpu_time_used = 0.0;
	processor->last_total_fingerprints = 0;
	processor->suppress_summary_print = false;

	processor->runner = runner;
	processor->config = runner->config;
#ifdef OLAF_GABOR
	Olaf_Spectral_Config spectral = {
		.sample_rate = runner->config->audioSampleRate,
		.hop = runner->config->audioStepSize,
		.sqrt_magnitude = runner->config->sqrtMagnitude,
	};
	processor->frontend = olaf_spectral_frontend_new(&spectral);
	if(!processor->frontend){ errno = ENOMEM; goto failed; }
#endif
	size_t bytes = olaf_features_bytes(processor->config);
	if (!bytes) { errno = EINVAL; goto failed; }
	void *memory = malloc(bytes);
	if (!memory) { errno = ENOMEM; goto failed; }
	processor->input.query = runner->mode == OLAF_RUNNER_MODE_QUERY;
	processor->features = olaf_features_bind(memory, bytes, processor->config, &processor->input);
	if (!processor->features) { free(memory); errno = EINVAL; goto failed; }
	processor->audio_data = (float *) calloc(processor->config->audioBlockSize , sizeof(float)); //Input audio samples

	if(!processor->audio_data){ errno = ENOMEM; goto failed; }
	if(runner->mode == OLAF_RUNNER_MODE_QUERY){
		processor->fp_matcher = olaf_fp_matcher_new(processor->config, runner->db, olaf_fp_matcher_callback_print_result);
		if(!processor->fp_matcher) goto failed;
	}
	processor->reader = olaf_reader_new(runner->config, raw_path);
	if(!processor->reader) goto failed;
	return processor;

failed: {
	int error = errno;
	olaf_stream_processor_destroy(processor);
	errno = error;
	return NULL;
}

}

void olaf_stream_processor_destroy(Olaf_Stream_Processor * processor){
	if(processor == NULL) return;
	olaf_fp_matcher_destroy(processor->fp_matcher);
	olaf_reader_destroy(processor->reader);
#ifdef OLAF_GABOR
	olaf_spectral_frontend_destroy(processor->frontend);
#endif
	free(processor->features);
	free(processor->audio_data);
	free(processor);
}

void olaf_stream_processor_set_result_callback(Olaf_Stream_Processor * processor,Olaf_FP_Matcher_Result_Callback callback){
	if(processor->fp_matcher) olaf_fp_matcher_set_callback_internal(processor->fp_matcher, callback);
}

void olaf_stream_processor_set_result_header(Olaf_Stream_Processor * processor,const char * result_header){
	if(processor->fp_matcher) olaf_fp_matcher_set_header(processor->fp_matcher, result_header);
}

// Supply one borrowed frame. The audio frontend owns overlap and short reads.
static void read_frame(Olaf_Stream_Processor *p){
	Olaf_Feature_Reader *input = &p->input;
	size_t hop = p->config->audioStepSize;
#ifdef OLAF_GABOR
	Olaf_Spectral_Frame frame;
	while (!olaf_spectral_frontend_next(p->frontend, &frame)) {
		if (olaf_spectral_frontend_failed(p->frontend)) { input->failed = true; return; }
		if (p->audio_eof) { input->closed = true; return; }
		size_t n = olaf_reader_read_samples(p->reader, p->audio_data);
		p->audio_eof = n < hop;
		if (olaf_reader_failed(p->reader) ||
		    !olaf_spectral_frontend_feed(p->frontend, p->audio_data, n) ||
		    (p->audio_eof && !olaf_spectral_frontend_flush(p->frontend))) {
			input->failed = true;
			return;
		}
	}
	input->frames = frame.power;
	input->power = true;
#else
	// The first hop primes the overlap. Include the last short hop once.
	if (!olaf_reader_total_samples_read(p->reader) && olaf_reader_read(p->reader, p->audio_data) < hop) {
		input->failed = olaf_reader_failed(p->reader);
		input->closed = true;
		return;
	}
	input->closed = olaf_reader_read(p->reader, p->audio_data) < hop;
	if (olaf_reader_failed(p->reader)) { input->failed = true; return; }
	Olaf_Runner *runner = p->runner;
	const float *window = olaf_fft_window(p->config->audioBlockSize);
	for (int j = 0; j < p->config->audioBlockSize; ++j)
		runner->fft_in[j] = p->audio_data[j] * window[j];
	pffft_transform_ordered(runner->fftSetup, runner->fft_in, runner->fft_out, 0, PFFFT_FORWARD);
	input->frames = runner->fft_out;
#endif
	input->count = 1;
}

bool olaf_stream_processor_run(Olaf_Stream_Processor *processor){
	Olaf_FP_DB_Writer *fp_db_writer = NULL;
	Olaf_FP_Matcher *fp_matcher = processor->fp_matcher;
	Olaf_FP_File_Writer *fp_file_writer = NULL;


	if(processor->runner->mode == OLAF_RUNNER_MODE_STORE || processor->runner->mode == OLAF_RUNNER_MODE_DELETE){
		fp_db_writer = olaf_fp_db_writer_new(processor->runner->db,processor->audio_identifier);
	}else if(processor->runner->mode == OLAF_RUNNER_MODE_PRINT ){
		fp_file_writer = olaf_fp_file_writer_new(stdout);
		olaf_fp_file_writer_write_header(fp_file_writer);
	} else if(processor->runner->mode == OLAF_RUNNER_MODE_CACHE ){
		//create a cache file writer
		fp_file_writer = olaf_fp_file_writer_new(processor->runner->fp_cache_file);
		olaf_fp_file_writer_write_header(fp_file_writer);
	}

	clock_t start = clock(), end;
	double cpu_time_used;
	const Olaf_Feature_Totals *totals = olaf_features_totals(processor->features);
	Olaf_Feature_Batch batch;
	Olaf_Status status;
	for (;;) {
		status = olaf_features_next(processor->features, &batch);
		if (status == OLAF_NEED_INPUT) {
			if (totals->frames && totals->frames % 100 == 0 && processor->orig_path &&
			    strcmp(processor->orig_path, "stdin") == 0) {
				double seconds = (double)olaf_reader_total_samples_read(processor->reader) / processor->config->audioSampleRate;
				fprintf(stderr, "Time: %.3fs  fps: %zu \n", seconds, totals->fingerprints);
			}
			read_frame(processor);
			continue;
		}
		if (status != OLAF_READY) break;
		if (!batch.fingerprint_count) continue;
		Olaf_Fingerprints view = olaf_features_view(&batch);
		switch (processor->runner->mode) {
			case OLAF_RUNNER_MODE_QUERY: olaf_fp_matcher_match(fp_matcher, &view); break;
			case OLAF_RUNNER_MODE_STORE: olaf_fp_db_writer_store(fp_db_writer, &view); break;
			case OLAF_RUNNER_MODE_DELETE: olaf_fp_db_writer_delete(fp_db_writer, &view); break;
			case OLAF_RUNNER_MODE_PRINT:
			case OLAF_RUNNER_MODE_CACHE: olaf_fp_file_writer_write(fp_file_writer, &view); break;
			default: break;
		}
	}
	if (status == OLAF_ERROR) {
		if (fp_db_writer) olaf_fp_db_writer_discard(fp_db_writer);
		if (fp_file_writer) olaf_fp_file_writer_destroy(fp_file_writer, NULL, processor->runner->fp_meta_file);
		return false;
	}
	if (totals->peak_overflows || totals->fingerprint_overflows)
		fprintf(stderr, "FFT capacity reached: %zu dropped peaks, %zu fingerprint overflows\n",
		        totals->peak_overflows, totals->fingerprint_overflows);
	double audioDuration = (double) olaf_reader_total_samples_read(processor->reader) / (double) processor->config->audioSampleRate;

	if(processor->runner->mode == OLAF_RUNNER_MODE_QUERY){
		//use the fingerprints to match with the reference database
		//report matches if found
		olaf_fp_matcher_print_header(fp_matcher);
		olaf_fp_matcher_print_results(fp_matcher);

	}else if(processor->runner->mode == OLAF_RUNNER_MODE_STORE){
		//use the fp's to store in the db
		olaf_fp_db_writer_destroy(fp_db_writer,true);
		Olaf_Resource_Metadata meta_data;
		meta_data.duration = (float) audioDuration;
		if(processor->orig_path == NULL){
			fprintf(stderr,"Original path is NULL, please add the parameter");
		}else{
			snprintf(meta_data.path,sizeof(meta_data.path),"%s",processor->orig_path);
		}
		meta_data.fingerprints = totals->fingerprints;
		olaf_db_store_meta_data(processor->runner->db,&processor->audio_identifier,&meta_data);
	} else if(processor->runner->mode == OLAF_RUNNER_MODE_DELETE){
		olaf_fp_db_writer_destroy(fp_db_writer,false);
		olaf_db_delete_meta_data(processor->runner->db,&processor->audio_identifier);
	} else if(processor->runner->mode == OLAF_RUNNER_MODE_PRINT || processor->runner->mode == OLAF_RUNNER_MODE_CACHE){

		Olaf_Resource_Metadata meta_data;
		meta_data.duration = (float) audioDuration;
		if(processor->orig_path == NULL){
			fprintf(stderr,"Original path is NULL, please add the parameter");
		}else{
			snprintf(meta_data.path,sizeof(meta_data.path),"%s",processor->orig_path);
		}
		meta_data.fingerprints = totals->fingerprints;
		olaf_fp_file_writer_destroy(fp_file_writer,&meta_data,processor->runner->fp_meta_file);
	}

	//for timing statistics
	end = clock();
    cpu_time_used = ((double) (end - start)) / CLOCKS_PER_SEC;
    double ratio = audioDuration / cpu_time_used;

	const char* verb = "Processed";
	if(processor->runner->mode == OLAF_RUNNER_MODE_STORE){
		verb = "Stored";
	} else if(processor->runner->mode == OLAF_RUNNER_MODE_QUERY){
		verb = "Matched";
	}else if(processor->runner->mode == OLAF_RUNNER_MODE_DELETE){
		verb = "Deleted";
	}else if(processor->runner->mode == OLAF_RUNNER_MODE_PRINT){
		verb = "Printed";
	}else if(processor->runner->mode == OLAF_RUNNER_MODE_CACHE){
		verb = "Cached";
	}
	double fingerprintspersecond = totals->fingerprints / audioDuration;
	processor->last_audio_duration = audioDuration;
	processor->last_cpu_time_used = cpu_time_used;
	processor->last_total_fingerprints = totals->fingerprints;
	if(!processor->suppress_summary_print){
		fprintf(stderr,"%s %lu fp's from %.1fs (%.0f fp/s) in %.3fs (%.0f times realtime)\n",verb,totals->fingerprints, audioDuration,fingerprintspersecond,cpu_time_used,ratio);
	}
	return true;
}

void olaf_stream_processor_process(Olaf_Stream_Processor *processor){
	if (!olaf_stream_processor_run(processor)) fprintf(stderr, "Error reading FFT features\n");
}

double olaf_stream_processor_audio_duration(Olaf_Stream_Processor * processor){
	return processor->last_audio_duration;
}

double olaf_stream_processor_cpu_time(Olaf_Stream_Processor * processor){
	return processor->last_cpu_time_used;
}

size_t olaf_stream_processor_total_fingerprints(Olaf_Stream_Processor * processor){
	return processor->last_total_fingerprints;
}

void olaf_stream_processor_set_suppress_summary(Olaf_Stream_Processor * processor, bool suppress){
	processor->suppress_summary_print = suppress;
}
