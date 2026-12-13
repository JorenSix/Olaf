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
 * @file olaf_db_mem_pack.h
 *
 * @brief Packs a fingerprint hash and time stamp into a single uint64_t for
 * the in-memory database: the 48 most significant bits hold the hash, the
 * 16 least significant bits the time stamp. Shared between olaf_db_mem.c
 * and the unit tests so the packing format has a single definition.
 *
 */

#ifndef OLAF_DB_MEM_PACK_H
#define OLAF_DB_MEM_PACK_H
	#include <stdint.h>

	#include <stdbool.h>
	#include <errno.h>

	/** Store a 48-bit hash and 16-bit hop index. On failure leave packed unchanged. */
	static inline bool olaf_db_mem_try_pack(uint64_t hash, uint32_t t, uint64_t *packed){
		if(hash > (UINT64_MAX >> 16) || t > UINT16_MAX || !packed) return false;
		*packed = (hash << 16) | t;
		return true;
	}

	/** Return zero and set errno to ERANGE on overflow. Use olaf_db_mem_try_pack() to distinguish a valid zero. */
	static inline uint64_t olaf_db_mem_pack(uint64_t hash, uint32_t t){
		uint64_t packed;
		if(olaf_db_mem_try_pack(hash, t, &packed)) return packed;
		errno = ERANGE;
		return 0;
	}

	/** Recover the hash and anchor hop from a memory database record. */
	static inline void olaf_db_mem_unpack(uint64_t packed, uint64_t * hash, uint32_t * t){
		*hash = (packed >> 16);
		*t = (uint32_t)((uint16_t) packed) ;
	}
#endif // OLAF_DB_MEM_PACK_H
