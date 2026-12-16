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
 * @file olaf_fp_file_writer.h
 *
 * @brief Writes extracted fingerprints and resource metadata to a CSV cache file.
 *
 * The cache can later be stored in a database with olaf_fp_db_writer_cache.h.
 */

#ifndef OLAF_FP_FILE_WRITER_H
#define OLAF_FP_FILE_WRITER_H
	#include <stdint.h>

	#include "olaf_fp_extractor.h"
	#include "olaf_resource_meta_data.h"
	
	/** @struct Olaf_FP_File_Writer
     * @brief Writes a recording’s fingerprints to a CSV stream.
     * @see olaf_fp_file_writer_new
     * @see olaf_fp_file_writer_destroy
     */
    /** @typedef Olaf_FP_File_Writer
     *  Handle returned by @ref olaf_fp_file_writer_new.
     */
    typedef struct Olaf_FP_File_Writer Olaf_FP_File_Writer;

	/**
	 * @brief      Create a new file writer
	 *
	 * @param      output_file  The output file to write fingerprints to.
	 *
	 * @return     State information related to file writer.
	 */
	Olaf_FP_File_Writer * olaf_fp_file_writer_new( FILE * output_file);

	/**
	 * @brief      Write the header line to the file.
	 *
	 * @param      file_writer  The olaf fp file writer state information.
	 */
	void olaf_fp_file_writer_write_header(Olaf_FP_File_Writer * file_writer);

	/**
	 * @brief      Print the fingerprints to a file.
	 *
	 * @param      olaf_fp_file_writer  The olaf fp file writer state information.
	 * @param      fingerprints         The fingerprint list to store.
	 */
	void olaf_fp_file_writer_write( Olaf_FP_File_Writer * olaf_fp_file_writer, Olaf_Fingerprints * fingerprints);

	/**
	 * @brief      Write optional metadata and close both output streams except stdout.
	 *
	 * @param      olaf_fp_file_writer  The olaf fp file writer state info.
	 * @param      meta_data           The meta data related to the audio file.
	 * @param      fp_meta_file        The file to write meta data to.
	 */
	void olaf_fp_file_writer_destroy(Olaf_FP_File_Writer * olaf_fp_file_writer, Olaf_Resource_Metadata * meta_data, FILE * fp_meta_file);

#endif //OLAF_FP_FILE_WRITER_H
