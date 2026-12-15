// SPDX-License-Identifier: AGPL-3.0-or-later
import { readFileSync, writeSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
const { createDecoder } = await import(pathToFileURL(process.argv[2]));
const decoder = await createDecoder();
for (const filename of process.argv.slice(3)) {
  const file = decoder.open(readFileSync(filename), { filename });
  try {
    file.configure({ stream: file.bestAudioStream(), sampleRate: 16000, channels: 1 });
    for (const chunk of file.chunks(4096)) {
      const bytes = Buffer.from(chunk.buffer, chunk.byteOffset, chunk.byteLength);
      for (let i = 0; i < bytes.length;) i += writeSync(1, bytes, i, bytes.length - i);
    }
  } finally {
    file.close();
  }
}
