// SPDX-License-Identifier: AGPL-3.0-or-later
// Offline screening only. Reads native float32 windows produced by peaks.c.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <lmdb.h>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <vector>
using namespace std;
using U = uint64_t;
using Entry = pair<U, U>;
using Clock = chrono::steady_clock;
struct Peak {
  int t, k;
  float m, x;
};
struct Choice {
  int b, c;
  float score;
};
struct Policy {
  int store, query, reuse, diverse, hash, radius, dt, df, search;
};
struct Stats {
  U generated = 0, wrapped = 0, repeated = 0, shared = 0, maxReuse = 0;
};
// Only used by the refinement experiment. The low 34 bits retain the
// classic hash, including the duration field used for ordered range lookup.
U refinement(Peak a, Peak b, Peak c, int mode) {
  const int magnitude = mode & 15, width = (mode >> 4) & 3;
  U extra = 0;
  if (magnitude) {
    // Power ratios 2, 4, 8, 16 are approximately 3, 6, 9 and 12 dB.
    const float ratio = float(1 << (1 + (magnitude - 1) % 4));
    const int distance = mode & 512 ? 8 : mode & 256 ? 16 : 32;
    if (magnitude <= 4 || abs(b.k - c.k) <= distance)
      extra = b.m > ratio * c.m ? 1 : c.m > ratio * b.m ? 2 : 0;
  }
  if (width) {
    int span = max({a.k, b.k, c.k}) - min({a.k, b.k, c.k});
    // 8, 16 or 32 bins. Even 256 / 8 fits in six bits.
    extra |= U(span >> (width + 2)) << 2;
  }
  if (mode & 64)
    extra |= U(abs((b.t - a.t) - (c.t - b.t)) >= 24) << 8;
  return extra << 34;
}

U key(Peak a, Peak b, Peak c, int mode) {
  int t = c.t - a.t, left = b.t - a.t;
  int x = abs(a.k - b.k), y = abs(c.k - b.k);
  U prefix = (a.k > b.k) | ((b.k > c.k) << 1) | ((c.k > a.k) << 2) |
             ((left > t - left) << 6) | ((x > y) << 7);
  if (mode == 10)
    prefix |= U(3 * left / t) << 3;
  if (mode == 4)
    prefix |= U(left / 5) << 3;
  // Three unused bits immediately above the order flags. The default
  // adjacent gaps are 2..33 hops, so each code fits without truncation.
  if (mode == 11 || mode == 12)
    prefix |= U((left - 2) / (mode == 11 ? 8 : 4)) << 3;
  if (mode == 13 || mode == 14)
    prefix |= U((mode == 13 ? 4 : 8) * left / t) << 3;
  if (mode == 15)
    prefix |= U(abs(2 * left - t) / 4) << 3;
  if (mode == 16)
    prefix |= U(min(left, t - left) / 5) << 3;
  // Replace the sign flag so that nearly equal gaps share one code.
  if (mode >= 17 && mode <= 22) {
    prefix &= ~(U(1) << 6);
    int diff = 2 * left - t;
    int margin = mode == 17   ? 2
                 : mode == 18 ? 4
                 : mode == 19 ? 8
                 : mode == 20 ? t / 3
                 : mode == 21 ? t / 5
                              : t / 2;
    prefix |= U((diff > margin) - (diff < -margin) + 1) << 3;
  }
  // A single extra bit distinguishes strongly asymmetric triplets.
  if (mode >= 23 && mode <= 25)
    prefix |= U(abs(2 * left - t) >= (mode - 19) * 4) << 3;
  int scale = (mode == 6 || mode == 8) ? 4 : 2;
  auto bin = [&](Peak p) { return int(round((p.k + p.x) * scale)); };
  int f = mode >= 5 && mode <= 8 ? bin(a) : mode == 1 ? a.k : a.k / 2;
  int step = mode == 2 ? 2 : mode == 3 ? 1 : 4;
  int d = mode >= 7 && mode <= 8 ? abs(bin(b) - bin(a)) : x / step;
  int e = mode >= 7 && mode <= 8 ? abs(bin(c) - bin(b)) : y / step;
  if (mode == 0 || mode == 4 || mode == 9 || mode >= 10)
    prefix |= (U(f) << 8) | (U(d) << 16) | (U(e) << 22);
  else
    prefix |= (U(f) << 8) | (U(d) << 19) | (U(e) << 29);
  if ((mode == 126 || mode == 127) && a.k == c.k)
    prefix |= U(a.m > 4 * c.m ? 1 : c.m > 4 * a.m ? 2 : 0) << 3;
  if (mode == 126 && a.k < 16)
    prefix |= U((x >> 1) & 1) << 5;
  if (mode >= 128)
    return refinement(a, b, c, mode) | (prefix << 6) | U(t & 63);
  return mode == 9 ? (prefix << 7) + t : (prefix << 6) + (t & 63);
}
vector<Entry> extract(string file, int limit, Policy p, Stats &stats) {
  ifstream in(file, ios::binary);
  if (!in)
    throw runtime_error(file);
  int frame, n;
  Peak v[60];
  vector<Entry> out;
  unordered_map<int, int> uses;
  set<int> anchors;
  auto id = [&](int i) { return v[i].t * 512 + v[i].k; };
  while (in.read((char *)&frame, 4)) {
    if (!in.read((char *)&n, 4) || n < 1 || n > 60 ||
        !in.read((char *)v, n * sizeof(Peak)))
      throw runtime_error("corrupt trace");
    for (int i = 0; i < n && v[i].t <= frame - 33; i++) {
      auto valid = [&](int j, int k) {
        int t = v[k].t - v[j].t, f = abs(v[k].k - v[j].k);
        return t >= 2 && t <= p.dt && f >= 1 && f <= p.df &&
               (!p.reuse || uses[id(k)] < p.reuse);
      };
      Choice best[8];
      int count = 0;
      for (int j = i + 1; j < n && v[j].t - v[i].t <= p.dt; j++)
        if (valid(i, j))
          for (int k = j + 1; k < n && v[k].t - v[j].t <= p.dt; k++)
            if (valid(j, k)) {
              Choice c{j, k, v[j].m * v[k].m};
              int keep = p.diverse || p.reuse ? 8 : limit;
              if (count < keep)
                best[count++] = c;
              else {
                auto low =
                    min_element(best, best + count, [](Choice a, Choice b) {
                      return a.score < b.score;
                    });
                if (low->score < c.score)
                  *low = c;
              }
            }
      if (!count)
        continue;
      if (!anchors.insert(id(i)).second)
        stats.repeated++;
      if (p.diverse || p.reuse)
        stable_sort(best, best + count,
                    [](Choice a, Choice b) { return a.score > b.score; });
      int selected = 0;
      for (int q = 0; q < count && selected < limit; q++) {
        auto [b, c, score] = best[q];
        if (p.reuse && (uses[id(b)] >= p.reuse || uses[id(c)] >= p.reuse))
          continue;
        bool shared = q && (b == best[0].b || b == best[0].c ||
                            c == best[0].b || c == best[0].c);
        if (q && p.diverse >= 3 &&
            score < best[0].score * (p.diverse - 2) * 0.1f)
          continue;
        if (shared && (p.diverse == 1 ||
                       (p.diverse == 2 && score < best[0].score * 0.5f)))
          continue;
        stats.shared += shared;
        for (int k : {b, c})
          stats.maxReuse = max(stats.maxReuse, U(++uses[id(k)]));
        stats.wrapped += v[c].t - v[i].t >= 64;
        out.emplace_back(key(v[i], v[b], v[c], p.hash), id(i));
        selected++;
      }
    }
  }
  stats.generated += out.size();
  return out;
}
void check(int rc) {
  if (rc)
    throw runtime_error(mdb_strerror(rc));
}
U lmdb(const vector<Entry> &index, string path) {
  MDB_env *env;
  MDB_txn *txn;
  MDB_dbi db;
  if (!filesystem::create_directory(path))
    throw runtime_error("need fresh LMDB directory");
  check(mdb_env_create(&env));
  check(mdb_env_set_mapsize(env, 1ULL << 37));
  check(mdb_env_open(env, path.c_str(), 0, 0600));
  check(mdb_txn_begin(env, nullptr, 0, &txn));
  check(mdb_dbi_open(
      txn, nullptr,
      MDB_INTEGERKEY | MDB_DUPSORT | MDB_DUPFIXED | MDB_INTEGERDUP, &db));
  for (auto [k, v] : index) {
    MDB_val a{8, &k}, b{8, &v};
    check(mdb_put(txn, db, &a, &b, 0));
  }
  check(mdb_txn_commit(txn));
  mdb_env_close(env);
  return filesystem::file_size(path + "/data.mdb");
}
// Fixed 256-occurrence blocks, delta keys and 19+21 bit postings.
// Directory contains the last key and start offset of each block.
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
U compact(const vector<Entry> &index, string path) {
  ofstream out(path, ios::binary);
  vector<Entry> directory;
  for (size_t i = 0; i < index.size(); i += 256) {
    size_t stop = min(i + 256, index.size());
    directory.emplace_back(index[stop - 1].first, U(out.tellp()));
    U prev = 0;
    for (size_t j = i; j < stop; j++) {
      auto [k, v] = index[j];
      U d = k - prev;
      prev = k;
      while (d >= 128) {
        out.put((d & 127) | 128);
        d >>= 7;
      }
      out.put(d);
      if (uint32_t(v) >= 524288 || (v >> 32) >= 2097152)
        throw runtime_error("posting too large");
      U posting = ((v >> 32) << 19) | uint32_t(v);
      for (int b = 0; b < 5; b++)
        out.put(posting >> (8 * b));
    }
  }
  U pos = out.tellp();
  for (auto [k, o] : directory) {
    out.write((char *)&k, 8);
    out.write((char *)&o, 8);
  }
  U count = index.size();
  out.write((char *)&pos, 8);
  out.write((char *)&count, 8);
  out.close();
  if (!out)
    throw runtime_error("compact write");
  U size = filesystem::file_size(path);
  int fd = open(path.c_str(), O_RDONLY);
  auto data =
      (unsigned char *)mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
  if (data == MAP_FAILED)
    throw runtime_error("compact mmap");
  // Check each posting in order including every restart.
  for (size_t i = 0; i < count; i += 256) {
    auto ptr = data + directory[i / 256].second;
    U key = 0;
    for (size_t j = i; j < min(i + 256, index.size()); j++) {
      int shift = 0;
      while (*ptr & 128) {
        key += U(*ptr++ & 127) << shift;
        shift += 7;
      }
      key += U(*ptr++) << shift;
      U v = 0;
      for (int b = 0; b < 5; b++)
        v |= U(*ptr++) << (8 * b);
      if (index[j] != Entry{key, ((v >> 19) << 32) | (v & 524287)})
        throw runtime_error("compact mismatch");
    }
  }
  munmap(data, size);
  close(fd);
  return size;
}

// Offset cells span four hops, so one alignment can straddle two of them.
// Compare rules for joining the halves. Each cell keeps votes per exact hop.
struct Cell {
  int count = 0, last = -1, runs = 0, first = 1 << 30, latest = -1, delta = 0;
  int hop[4] = {};
  vector<int> frames; // Diagnostic: exact distinct query anchors.
};
struct Join {
  const char *name;
  bool whole;     // Add the complete neighbour, an eight-hop tolerance.
  int extra, gap; // Additional votes and largest reference gap in hops.
  bool exact;     // Count distinct anchors over both halves.
};
const int never = 1 << 20; // Only strengthen a cell that passes by itself.
const Join joins[] = {
    {"control", false, -1, 0, false},   {"whole", true, 0, 1 << 30, true},
    {"window+0", false, 0, 125, false}, {"window+1", false, 1, 125, false},
    {"window+2", false, 2, 125, false}, {"window+4", false, 4, 125, false},
    {"window+6", false, 6, 125, false}, {"strengthen", false, never, 125, false},
};
// The four-hop window with most votes that crosses the boundary between a
// cell and the next one. Its tolerance equals that of a single cell. Report
// the strongest hop of the earlier half: tempo changes move later offsets.
int straddle(const Cell &a, const Cell &b, int &mode) {
  int best = 0;
  const bool early = a.first <= b.first;
  for (int s = 1; s < 4; s++) {
    int n = 0, peak = 0, at = 0;
    for (int i = 0; i < 4; i++) {
      int h = s + i, v = h < 4 ? a.hop[h] : b.hop[h - 4];
      n += v;
      if (v > peak && (h < 4) == early) {
        peak = v;
        at = h;
      }
    }
    if (n > best) {
      best = n;
      mode = at;
    }
  }
  return best;
}
void join(const unordered_map<U, Cell> &cells, const string &label) {
  const int minimum = 6;
  for (auto &rule : joins) {
    int top = 0, winner = 0, delta = 0, joined = 0;
    auto offer = [&](int count, int id, int d, int j) {
      // Prefer votes that did not need joining on a tie.
      if (count > top || (count == top && joined && !j)) {
        top = count;
        winner = id;
        delta = d;
        joined = j;
      }
    };
    for (auto &[code, a] : cells) {
      if (a.count >= minimum && a.runs >= 3)
        offer(a.count, uint32_t(code), a.delta, 0);
      if (rule.extra < 0)
        continue;
      auto next = cells.find(code + (U(1) << 32));
      if (next == cells.end())
        continue;
      auto &b = next->second;
      if (max(a.first, b.first) - min(a.latest, b.latest) > rule.gap)
        continue;
      int mode = 0, runs = max(a.runs, b.runs);
      int count = straddle(a, b, mode);
      if (rule.whole)
        count = a.count + b.count;
      if (rule.exact) {
        vector<int> all;
        set_union(a.frames.begin(), a.frames.end(), b.frames.begin(),
                  b.frames.end(), back_inserter(all));
        runs = all.size();
      }
      if (count <= max(a.count, b.count) || runs < 3)
        continue;
      bool passes = (a.count >= minimum && a.runs >= 3) ||
                    (b.count >= minimum && b.runs >= 3);
      if (count >= minimum + (passes ? 0 : rule.extra))
        offer(count, uint32_t(code), -(int(int32_t(code >> 32)) * 4 + mode), 1);
    }
    cout << rule.name << " " << label << " " << winner << " " << delta << " "
         << top << " " << joined << "\n";
  }
}

int main(int argc, char **argv) {
  if (argc < 10)
    return 1;
  Policy p{atoi(argv[1]), atoi(argv[2]), atoi(argv[3]),
           atoi(argv[4]), atoi(argv[5]), atoi(argv[6]),
           atoi(argv[7]), atoi(argv[8]), atoi(argv[9])};
  if (min(p.store, p.query) < 1 || max(p.store, p.query) > 8)
    return 1;
  ifstream refs("refs"), queries("queries");
  if (!refs || !queries)
    return 1;
  vector<Entry> index;
  string file;
  U samples, id = 0, total = 0;
  Stats stats;
  auto start = Clock::now();
  while (refs >> file >> samples) {
    total += samples;
    id++;
    for (auto [k, t] : extract(file, p.store, p, stats))
      index.emplace_back(k, ((t / 512) << 32) | id);
  }
  const bool pressure = argc >= 11 && string(argv[10]) == "--pressure";
  // Production policy with alternative rules for split offset cells.
  const bool joining = argc >= 11 && string(argv[10]) == "--join";
  // Keep the historical cap for old screens. Supply the new cap explicitly.
  const int cap = (pressure || joining) && argc == 12 ? stoi(argv[11]) : 2000;
  if (cap < 1)
    return 1;
  const bool coverage = argc >= 11 && string(argv[10]) == "--coverage";
  // A positive bound skips the range. A negative bound allows updates
  // to existing candidates but prevents creating new ones from that range.
  // Search 11 reproduces the merged FFT temporal coverage policy.
  const bool temporal = p.search == 11;
  const int bound = coverage && argc == 12 ? stoi(argv[11])
                    : temporal             ? -1024
                                           : 0;
  if (bound < -2000 || bound > 2000)
    return 1;
  const bool persist = argc > 10 && !pressure && !coverage && !joining;
  U bytes = persist ? lmdb(index, argv[10]) : 0;
  sort(index.begin(), index.end());
  index.erase(unique(index.begin(), index.end()), index.end());
  double seconds = chrono::duration<double>(Clock::now() - start).count();
  U packed = persist ? compact(index, string(argv[10]) + "/packed") : 0;
  U keys = 0, largest = 0, pairs = 0;
  double entropy = 0;
  for (size_t i = 0, j; i < index.size(); i = j) {
    for (j = i + 1; j < index.size() && index[j].first == index[i].first; j++)
      ;
    U n = j - i;
    keys++;
    largest = max(largest, n);
    pairs += n * (n - 1) / 2;
    double prob = double(n) / index.size();
    entropy -= prob * log2(prob);
  }
  cout << id << " " << total << " " << stats.generated << " " << index.size()
       << " " << keys << " " << largest << " " << pairs << " " << entropy << " "
       << stats.repeated << " " << stats.shared << " " << stats.maxReuse << " "
       << stats.wrapped << " " << bytes << " " << packed << " " << seconds
       << "\n";
  int expected, offset;
  while (queries >> file >> expected >> offset) {
    auto begin = Clock::now();
    Stats temp;
    Policy query = p;
    if (query.diverse >= 3)
      query.diverse = 0;
    auto fps = extract(file, p.query, query, temp);
    struct Vote {
      int count = 0, last = -1, delta = 0;
      int first = -1, latest = -1, lastWeight = 0;
      // Offline diagnostic fields only. Production keeps first/last timestamps.
      uint16_t regions = 0, fine = 0;
      int frameVotes = 0, rare = 0, medium = 0, cool = 0;
    };
    unordered_map<U, Vote> votes;
    unordered_map<U, Cell> cells;
    U unrelated = 0;
    int visits = 0, full = 0;
    // Group repeated batches by (frame, bin) for exact anchor counting.
    const bool independent = p.search == 4 || p.search == 5 || p.search == 7;
    if (independent)
      stable_sort(fps.begin(), fps.end(),
                  [](auto a, auto b) { return a.second < b.second; });
    for (auto [k, anchor] : fps) {
      int t = anchor / 512;
      U mask = p.hash == 9 ? 127 : 63;
      // 124 adds a one-hop radius for tightly grouped low anchors.
      int radius = p.radius;
      if (radius == 24 || radius == 124) {
        int x = (k >> 22) & 63, y = (k >> 28) & 63;
        bool tight = radius == 124 && ((k >> 14) & 255) < 8 && x < 8 && y < 8;
        radius = tight ? 1 : (x == y ? 2 : 4);
      }
      U lo = k - radius, hi = k + radius;
      if (p.search && !temporal) {
        lo = max(lo, k & ~mask);
        hi = min(hi, k | mask);
      }
      auto it = lower_bound(index.begin(), index.end(), Entry{lo, 0});
      // Diagnostic only. Account for the entire range before the result
      // buffer truncates it. Exclude all offsets of the source recording.
      if (pressure)
        for (auto hit = it; hit != index.end() && hit->first <= hi; ++hit)
          unrelated += uint32_t(hit->second) != uint32_t(expected);
      if (index.end() - it > cap && it[cap].first <= hi) {
        full++;
        if (p.search == 2)
          continue;
      }
      // Skip frequent ranges using a single bounded look-ahead.
      if (p.search == 6 && index.end() - it > 32 && it[32].first <= hi)
        continue;
      bool crowded =
          bound && index.end() - it > abs(bound) && it[abs(bound)].first <= hi;
      if (crowded && bound > 0)
        continue;
      int rangeClass = 0;
      if (coverage)
        for (int cap : {64, 256, 1024})
          rangeClass += index.end() - it > cap && it[cap].first <= hi;
      int weight = 1;
      if (p.search == 7 || p.search == 8) {
        // Integer inverse-frequency approximation, in quarter votes.
        weight = 4;
        for (int cutoff : {4, 16, 64})
          if (index.end() - it > cutoff && it[cutoff].first <= hi)
            --weight;
      }
      for (int j = 0; j < cap && it != index.end() && it->first <= hi;
           j++, it++) {
        visits++;
        int delta = int(it->second >> 32) - int(t);
        U code = (U((-delta) >> 2) << 32) | uint32_t(it->second);
        if (joining) {
          if (crowded && cells.find(code) == cells.end())
            continue;
          auto &c = cells[code];
          int ref = int(it->second >> 32);
          c.count++;
          c.runs += c.last != t;
          c.last = t;
          c.hop[(-delta) & 3]++;
          c.first = min(c.first, ref);
          c.latest = max(c.latest, ref);
          c.delta = delta;
          if (c.frames.empty() || c.frames.back() != t)
            c.frames.push_back(t);
          continue;
        }
        if (crowded && votes.find(code) == votes.end())
          continue;
        auto &v = votes[code];
        if (p.search == 3 && v.last == int(t))
          continue;
        if (independent && v.last == int(anchor)) {
          if (weight > v.lastWeight) {
            v.count += weight - v.lastWeight;
            v.lastWeight = weight;
          }
          continue;
        }
        if (coverage) {
          v.regions |= 1u << ((t >> 6) & 15);
          v.fine |= 1u << ((t >> 5) & 15);
          v.rare += rangeClass == 0;
          v.medium += rangeClass <= 1;
          v.cool += rangeClass <= 2;
        }
        if (coverage || temporal)
          v.frameVotes += v.last != t;
        v.last = independent ? int(anchor) : t;
        int ref = int(it->second >> 32);
        v.first = v.first < 0 ? ref : min(ref, v.first);
        v.latest = max(ref, v.latest);
        v.lastWeight = weight;
        v.count += weight;
        v.delta = delta;
      }
    }
    if (joining) {
      for (auto &[code, c] : cells) {
        sort(c.frames.begin(), c.frames.end());
        c.frames.erase(unique(c.frames.begin(), c.frames.end()), c.frames.end());
      }
      join(cells, file + " " + to_string(expected) + " " + to_string(offset));
      continue;
    }
    if (coverage) {
      cout << file << " " << expected << " " << offset << " " << visits << " "
           << votes.size();
      for (auto &[code, v] : votes) {
        if (v.count < 3)
          continue;
        cout << " " << uint32_t(code) << "," << v.delta << "," << v.count << ","
             << v.latest - v.first << "," << __builtin_popcount(v.regions)
             << "," << __builtin_popcount(v.fine) << "," << v.frameVotes << ","
             << v.rare << "," << v.medium << "," << v.cool;
      }
      cout << "\n";
      continue;
    }
    // Match the existing first/last reference time check in olaf_fp_matcher.
    int span = p.search == 10 ? 125 : (p.search == 9 || p.search == 5 ? 32 : 0);
    int top = 0, winner = 0, delta = 0;
    for (auto &[code, v] : votes)
      if (v.count > top && v.latest - v.first >= span &&
          (!temporal || v.frameVotes >= 3)) {
        top = v.count;
        winner = uint32_t(code);
        delta = v.delta;
      }
    if (pressure)
      cout << unrelated << " ";
    cout << file << " " << expected << " " << offset << " " << winner << " "
         << delta << " " << top << " " << fps.size() << " " << visits << " "
         << full << " "
         << chrono::duration<double, milli>(Clock::now() - begin).count()
         << "\n";
  }
}
