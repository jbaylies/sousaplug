// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// T-011 DIMENSIONAL SHATTER harness (framework-free: WaveguideMesh, ShatterEngine, ShatterTelemetryConsumer,
// parameter contract). Sections:
//   S1  Topology + junction: 240/24/108 edges, port/partner symmetry, prime lengths, Householder orthogonality
//       ||S^T S - I|| for every node over the whole (g, h) range, stub admittances >= 0 even for out-of-range /
//       non-finite inputs; the signed-stub counterexample (|Gamma| > 1) that the design rules out
//   S2  Passivity: with zero input the storage energy never grows across a block, under adversarial automation of
//       every mesh parameter on every block (and hard 0 <-> 1 switching), and decays at the set RT60
//   S3  Robustness: extreme / non-finite input, random automation and block sizes at 44.1-192 kHz: always finite,
//       NaN never poisons the mesh
//   S4  Decay calibration: measured T20-RT60 vs Decay at 2D / 3D and Size 50 / 100 / 200 %; Damp shortens HF decay
//   S5  Localization (Family 261 contrast): spatial participation ratio and return probability after single-node
//       kicks, 2D vs 3D vs disorder; monotonic in Dimension; stereo spread of a hard-left burst
//   S6  Block-size invariance (bit-identical output for 1 / 3 / 64 / 512 / random blocks, stereo and mono)
//   S7  Bypass (parameter + host, bit-exact when settled), Mix 0 % = dry, Output gain, tail end
//   S8  Telemetry: frame cadence, field ranges, nodeLevel normalisation, consumer accumulation / live timeout
//   S9  Parameter contract: HostIDs, IDs, text round trips, skew centres, Dimension -> coupling map
//   S10 Real time: 0 allocations in process() under automation, unprepared pass-through, re-prepare
//   S11 CPU benchmark (opt-in, label `benchmark`)
//
//   clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
//           tests/dsp/shatter_validation.cpp -o shatter_validation && ./shatter_validation

#include "plugins/dimensional_shatter/dsp/shatter_engine.h"
#include "plugins/dimensional_shatter/source/shatter_telemetry_consumer.h"
#include "tests/dsp/dsp_test_util.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <random>
#include <set>
#include <vector>

// ---- allocation counter (counts only while a test opts in) ------------------------------------------------
namespace
{
thread_local bool tCountAllocs = false;
std::atomic<long> gAudioAllocs { 0 };
} // namespace

void* operator new (std::size_t n)
{
    if (tCountAllocs)
        gAudioAllocs.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (n == 0 ? 1 : n))
        return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void* operator new (std::size_t n, std::align_val_t al)
{
    if (tCountAllocs)
        gAudioAllocs.fetch_add (1, std::memory_order_relaxed);
    const std::size_t alignment = static_cast<std::size_t> (al);
    const std::size_t size = n == 0 ? alignment : ((n + alignment - 1) / alignment) * alignment;
#ifdef _WIN32
    if (void* p = _aligned_malloc (size, alignment))
        return p;
#else
    if (void* p = std::aligned_alloc (alignment, size))
        return p;
#endif
    throw std::bad_alloc();
}
void operator delete (void* p, std::align_val_t) noexcept
{
#ifdef _WIN32
    _aligned_free (p);
#else
    std::free (p);
#endif
}
void operator delete (void* p, std::size_t, std::align_val_t al) noexcept { operator delete (p, al); }

using namespace sousa;
using namespace sousa::shatter;
using sousa::test::db;

namespace
{

struct AudioScope
{
    AudioScope() { tCountAllocs = true; }
    ~AudioScope() { tCountAllocs = false; }
};

bool allFinite (const std::vector<float>& v)
{
    for (float x : v)
        if (! std::isfinite (x))
            return false;
    return true;
}

std::unique_ptr<ShatterEngine> makeEngine (double fs, std::initializer_list<std::pair<int, float>> values)
{
    auto e = std::make_unique<ShatterEngine>();
    for (const auto& [i, v] : values)
        e->setParameter (i, v);
    e->prepare (fs);
    return e;
}

/// Time-averaged participation ratio and return probability after single-node kicks (6 sources).
void kickStats (float coupling, float disorder, double& pr, double& ret)
{
    WaveguideMesh m;
    m.prepare();
    MeshParams p;
    p.coupling = coupling;
    p.disorder = disorder;
    p.rt60 = 8.0f;
    p.damp = 0.0f;
    m.updateCoefficients (p);
    const int sources[] = { nodeAtSheet (2, 2), nodeAtSheet (5, 5), nodeAtSheet (9, 3), nodeAtSheet (3, 9), nodeAtSheet (8, 8), nodeAtSheet (6, 1) };
    pr = ret = 0.0;
    for (int src : sources)
    {
        m.reset();
        m.kickNode (src, 1.0f);
        double E[kNodes] {};
        float z[kBlock] {}, yl[kBlock], yr[kBlock];
        for (int t = 0; t < 24000; t += kBlock) // 10 ms .. 500 ms window
        {
            m.clearEnergy();
            m.processBlock (z, z, yl, yr);
            if (t >= 480)
                for (int n = 0; n < kNodes; ++n)
                    E[n] += m.nodeEnergy()[std::size_t (n)];
        }
        double s = 0.0, s2 = 0.0;
        for (double e : E)
        {
            s += e;
            s2 += e * e;
        }
        pr += s * s / (kNodes * s2) / 6.0;
        ret += E[src] / s / 6.0;
    }
}

/// Measured RT60 from the T20 slope (-5 .. -25 dB) of the Schroeder backward integral of a wet noise-burst decay.
double measureRt60 (float rt, float dim, float size, float damp, int weighting /*0 broadband, 1 = 300 Hz, 2 = 5 kHz*/)
{
    const double fs = 48000.0;
    auto e = makeEngine (fs, { { params::mix, 100.0f }, { params::dimension, dim }, { params::decayS, rt }, { params::damp, damp }, { params::size, size } });
    std::mt19937 rng (7);
    std::normal_distribution<float> g (0.0f, 1.0f);
    const std::size_t burst = 24000, n = burst + std::size_t (fs * (rt * 1.4 + 0.5));
    std::vector<float> L (n, 0.0f), R (n, 0.0f);
    for (std::size_t i = 0; i < burst; ++i)
    {
        if (weighting == 0)
        {
            L[i] = 0.1f * g (rng);
            R[i] = 0.1f * g (rng);
        }
        else // narrowband excitation: a tone burst at the band centre (the band-pass below only removes the rest)
            L[i] = R[i] = 0.1f * float (std::sin (2.0 * sousa::test::kPi * (weighting == 1 ? 300.0 : 5000.0) * double (i) / fs));
    }
    e->process (L.data(), R.data(), int (n));
    // weighting: broadband, or an RBJ band-pass (Q 2) at 300 Hz (LF) / 5 kHz (HF, the Damp reference)
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    if (weighting != 0)
    {
        const double w0 = 2.0 * sousa::test::kPi * (weighting == 1 ? 300.0 : 5000.0) / fs, alpha = std::sin (w0) / (2.0 * 2.0);
        const double a0 = 1.0 + alpha;
        b0 = alpha / a0;
        b2 = -alpha / a0;
        a1 = -2.0 * std::cos (w0) / a0;
        a2 = (1.0 - alpha) / a0;
    }
    std::vector<double> w (n, 0.0);
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double x = 0.5 * (double (L[i]) + R[i]);
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        w[i] = y * y;
    }
    std::vector<double> edc (n + 1, 0.0);
    for (std::size_t i = n; i-- > burst;)
        edc[i] = edc[i + 1] + w[i];
    const std::size_t start = burst + 480;
    const double e0 = edc[start];
    double t5 = 0.0, t25 = 0.0;
    for (std::size_t i = start; i < n; ++i)
    {
        const double d = 10.0 * std::log10 (edc[i] / e0 + 1e-300);
        if (t5 == 0.0 && d < -5.0)
            t5 = double (i);
        if (t25 == 0.0 && d < -25.0)
        {
            t25 = double (i);
            break;
        }
    }
    return t25 > t5 && t5 > 0.0 ? 3.0 * (t25 - t5) / fs : -1.0;
}

/// Fraction of FFT bins (200 Hz - 8 kHz) holding half the energy of the wet impulse response (100 ms .. 1.47 s) for a
/// stereo impulse: low = few strong modes (pitched, crystalline), high = dense modal cloud.
double modalSpread (float dim, float dis)
{
    auto e = makeEngine (48000.0, { { params::mix, 100.0f }, { params::dimension, dim }, { params::disorder, dis }, { params::decayS, 3.0f }, { params::damp, 20.0f } });
    std::vector<float> L (72000, 0.0f), R (72000, 0.0f);
    L[0] = R[0] = 1.0f;
    for (std::size_t pos = 0; pos < L.size(); pos += 512)
    {
        const int n = static_cast<int> (std::min<std::size_t> (512, L.size() - pos));
        e->process (L.data() + pos, R.data() + pos, n);
        ShatterTelemetryFrame f;
        while (e->telemetry().tryPop (f))
        {
        }
    }
    const std::size_t N = 65536;
    std::vector<std::complex<double>> a (N);
    for (std::size_t i = 0; i < N; ++i)
        a[i] = 4800 + i < L.size() ? 0.5 * (double (L[4800 + i]) + R[4800 + i]) : 0.0;
    sousa::test::fft (a);
    const std::size_t lo = std::size_t (200.0 * N / 48000.0), hi = std::size_t (8000.0 * N / 48000.0);
    std::vector<double> p;
    double total = 0.0;
    for (std::size_t k = lo; k < hi; ++k)
    {
        p.push_back (std::norm (a[k]));
        total += p.back();
    }
    std::sort (p.begin(), p.end(), std::greater<double>());
    double acc = 0.0;
    std::size_t k = 0;
    while (acc < 0.5 * total)
        acc += p[k++];
    return double (k) / double (p.size());
}

// ---- S1 ----------------------------------------------------------------------------------------------------
void s1_topology()
{
    std::printf ("\n[S1] Topology + junction orthogonality + stub admittance sign\n");
    const auto& t = topology();
    CHECK (t.numCommon == 240 && t.numSheet == 24 && t.numVolume == 108, "edge classes %d/%d/%d (want 240/24/108)", t.numCommon, t.numSheet, t.numVolume);

    int bad = 0, commonPerNodeMin = 99;
    const std::set<int> primes (Topology::kPrimes.begin(), Topology::kPrimes.end());
    for (int n = 0; n < kNodes; ++n)
    {
        const auto c = nodeCoords (n);
        bad += nodeAtSheet (c.i, c.j) != n;
        int common = 0;
        for (int k = 0; k < kPorts; ++k)
        {
            const int s = k * kNodes + n;
            const int p = t.partner[std::size_t (s)];
            if (t.edgeClass[std::size_t (s)] == EdgeClass::none)
            {
                bad += p != s || t.length[std::size_t (s)] != 0;
                continue;
            }
            common += t.edgeClass[std::size_t (s)] == EdgeClass::common;
            bad += t.partner[std::size_t (p)] != s;                                   // symmetric
            bad += (p / kNodes) != (k ^ 1);                                           // opposite port
            bad += t.length[std::size_t (p)] != t.length[std::size_t (s)];             // one length per edge
            bad += t.edgeClass[std::size_t (p)] != t.edgeClass[std::size_t (s)];
            bad += primes.count (t.length[std::size_t (s)]) == 0 || t.length[std::size_t (s)] < kMinLength;
        }
        commonPerNodeMin = std::min (commonPerNodeMin, common);
        bad += t.stubLength[std::size_t (n)] < kMinStub || t.stubLength[std::size_t (n)] > kMaxStub;
        bad += ! (t.stubWeight[std::size_t (n)] >= 0.0f && t.stubWeight[std::size_t (n)] <= 1.0f);
    }
    CHECK (bad == 0, "%d topology inconsistencies", bad);
    CHECK (commonPerNodeMin >= 2, "a node has only %d always-present edges (junction could become empty)", commonPerNodeMin);

    // Active edge count per lattice.
    WaveguideMesh m;
    m.prepare();
    auto activeEdges = [&] () {
        int e = 0;
        for (int s = 0; s < kSlots; ++s)
            e += t.partner[std::size_t (s)] > s && m.slotAdmittance (s) > 0.0f;
        return e;
    };
    MeshParams p;
    p.coupling = 0.0f;
    m.updateCoefficients (p);
    const int e2 = activeEdges();
    p.coupling = 1.0f;
    m.updateCoefficients (p);
    const int e3 = activeEdges();
    CHECK (e2 == 264 && e3 == 348, "active edges 2D %d (264), 3D %d (348)", e2, e3);
    std::printf ("  edges: 240 shared + 24 sheet seams + 108 interlayer; 2D sheet %d, 3D box %d\n", e2, e3);

    // Householder orthogonality over the whole (g, h) range, every node.
    double worst = 0.0;
    std::mt19937 rng (11);
    std::uniform_real_distribution<float> u01 (0.0f, 1.0f);
    for (int trial = 0; trial < 64; ++trial)
    {
        p.coupling = trial < 4 ? float (trial & 1) : u01 (rng);
        p.disorder = trial < 4 ? float (trial >> 1) : u01 (rng);
        m.updateCoefficients (p);
        for (int n = 0; n < kNodes; ++n)
            worst = std::max (worst, m.junctionOrthogonalityError (n));
    }
    CHECK (worst < 1.0e-12, "junction not orthogonal: %.3g", worst);
    std::printf ("  max |S^T S - I| over 64 (g, h) settings x 144 nodes: %.2e\n", worst);

    // Stub admittance is non-negative for every input, including out-of-range and non-finite ones.
    float minY = 1.0f;
    for (float h : { -1.0f, -0.0f, 0.0f, 0.3f, 1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                     -std::numeric_limits<float>::infinity() })
    {
        p.disorder = h;
        m.updateCoefficients (p);
        for (int n = 0; n < kNodes; ++n)
            minY = std::min (minY, m.stubAdmittance (n));
        for (int n = 0; n < kNodes; ++n)
            worst = std::max (worst, m.junctionOrthogonalityError (n));
    }
    CHECK (minY >= 0.0f && worst < 1.0e-12, "stub admittance %.3g / orthogonality %.3g for out-of-range disorder", double (minY), worst);

    // Counterexample: the sketch's signed stub Y0 = h w_x (w in [-1, 1]) in the pressure-wave junction. Seen from one
    // port, Gamma = (Y_port - Y_rest) / (Y_port + Y_rest) with Y_rest = sum of the other admittances + Y0.
    int active = 0;
    double worstGamma = 0.0;
    for (int n = 0; n < kNodes; ++n)
    {
        const double w = 2.0 * t.stubWeight[std::size_t (n)] - 1.0;
        const double y0 = double (kStubAdmittance) * w; // signed, h = 1
        double ports = 0.0;
        for (int k = 0; k < kPorts; ++k)
            ports += t.edgeClass[std::size_t (k * kNodes + n)] == EdgeClass::common ? 1.0 : 0.0;
        const double rest = ports - 1.0 + y0;
        const double gamma = std::abs ((1.0 - rest) / (1.0 + rest));
        worstGamma = std::max (worstGamma, gamma);
        active += gamma > 1.0;
    }
    CHECK (active > 0, "expected the signed-stub sketch to be active somewhere");
    std::printf ("  signed-stub sketch (Y0 = h w, h = 1): %d / 144 junctions active, worst |Gamma| = %.1f  -> ruled out\n", active, worstGamma);
}

// ---- S2 ----------------------------------------------------------------------------------------------------
void s2_passivity()
{
    std::printf ("\n[S2] Passivity: zero-input energy never grows, under any automation\n");
    std::mt19937 rng (21);
    std::uniform_real_distribution<float> u01 (0.0f, 1.0f);
    std::normal_distribution<float> g (0.0f, 1.0f);

    auto randomParams = [&] () {
        MeshParams p;
        p.coupling = u01 (rng);
        p.disorder = u01 (rng);
        p.rt60 = 0.2f + 11.8f * u01 (rng);
        p.damp = u01 (rng);
        p.meshRate = 24000.0 + 72000.0 * u01 (rng);
        return p;
    };

    for (int scenario = 0; scenario < 3; ++scenario)
    {
        WaveguideMesh m;
        m.prepare();
        float xl[kBlock], xr[kBlock], yl[kBlock], yr[kBlock], z[kBlock] {};
        for (int b = 0; b < 200; ++b) // fill the mesh with noise under random parameters
        {
            m.updateCoefficients (randomParams());
            for (int i = 0; i < kBlock; ++i)
            {
                xl[i] = g (rng);
                xr[i] = g (rng);
            }
            m.processBlock (xl, xr, yl, yr);
        }

        double e = m.storedEnergy(), worstRatio = 0.0;
        const double e0 = e;
        int grew = 0;
        bool finite = true;
        for (int b = 0; b < 3000; ++b)
        {
            MeshParams p = randomParams();
            if (scenario == 1) // hard switching every block, slowest decay, no damping: the hardest case
            {
                p.coupling = float (b & 1);
                p.disorder = float ((b >> 1) & 1);
                p.rt60 = 12.0f;
                p.damp = float ((b >> 2) & 1);
                p.meshRate = (b & 8) ? 24000.0 : 96000.0;
            }
            else if (scenario == 2) // frozen, slowest decay
            {
                p.coupling = 0.5f;
                p.disorder = 1.0f;
                p.rt60 = 12.0f;
                p.damp = 0.0f;
                p.meshRate = 48000.0;
            }
            m.updateCoefficients (p);
            m.processBlock (z, z, yl, yr);
            const double next = m.storedEnergy();
            finite = finite && std::isfinite (next) && std::isfinite (yl[0]) && std::isfinite (yr[kBlock - 1]);
            worstRatio = std::max (worstRatio, next / e);
            grew += next > e * (1.0 + 2.0e-6); // float rounding headroom only
            e = next;
        }
        const char* names[] = { "random automation every block", "hard 0/1 switching, RT60 12 s", "frozen, RT60 12 s, Disorder 100 %" };
        CHECK (grew == 0 && finite, "%s: energy grew in %d of 3000 blocks (worst ratio %.9f)", names[scenario], grew, worstRatio);
        std::printf ("  %-36s worst E(n+1)/E(n) = %.9f, E after 3000 blocks = %.1f dB re start\n", names[scenario], worstRatio, 10.0 * std::log10 (e / e0));
        if (scenario == 2)
        {
            // 3000 blocks = 1.0 s at 48 kHz: RT60 12 s means -5 dB/s; allow the stored-energy lag (in-flight mix).
            const double dbPerSec = 10.0 * std::log10 (e / e0) / (3000.0 * kBlock / 48000.0);
            CHECK (dbPerSec < -3.5 && dbPerSec > -7.0, "frozen decay %.2f dB/s (want ~-5 dB/s for RT60 12 s)", dbPerSec);
        }
    }
}

// ---- S3 ----------------------------------------------------------------------------------------------------
void s3_robustness()
{
    std::printf ("\n[S3] Robustness: extreme input, random automation and block sizes, 44.1-192 kHz\n");
    std::mt19937 rng (31);
    std::uniform_real_distribution<float> u01 (0.0f, 1.0f);
    std::normal_distribution<float> g (0.0f, 1.0f);
    std::uniform_int_distribution<int> blockDist (1, 2048);

    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        auto e = makeEngine (fs, { { params::decayS, 12.0f }, { params::damp, 0.0f }, { params::mix, 100.0f } });
        const int total = int (fs * 3.0);
        std::vector<float> L (static_cast<std::size_t> (total)), R (static_cast<std::size_t> (total));
        for (int i = 0; i < total; ++i)
        {
            const double t = double (i) / fs;
            float x = 0.0f;
            switch (int (t * 6.0))
            {
                case 0: x = 1.0f; break;                                    // DC
                case 1: x = (i & 1) ? 1.0e4f : -1.0e4f; break;              // full-band +80 dB square at Nyquist
                case 2: x = 10.0f * g (rng); break;                         // +20 dB noise
                case 3: x = (i % 4801 == 0) ? 1000.0f : 0.0f; break;        // impulses
                case 4: x = (i % 97 == 0) ? std::numeric_limits<float>::quiet_NaN() : ((i % 89 == 0) ? std::numeric_limits<float>::infinity() : 0.5f * g (rng)); break;
                default: x = float (std::sin (2.0 * 3.14159265358979 * 220.0 * t)); break;
            }
            L[std::size_t (i)] = x;
            R[std::size_t (i)] = (i % 3 == 0) ? -x : x;
        }
        std::vector<float> dryL = L;
        int pos = 0;
        while (pos < total)
        {
            const int n = std::min (total - pos, blockDist (rng));
            for (int k = 0; k < 3; ++k)
            {
                const int idx = int (u01 (rng) * params::count) % params::count;
                const auto& s = params::spec (idx);
                e->setParameter (idx, s.minValue + u01 (rng) * (s.maxValue - s.minValue));
            }
            e->process (L.data() + pos, R.data() + pos, n);
            pos += n;
        }
        // Output may be non-finite only where the input itself was (dry path); the mesh must never be poisoned.
        int badSamples = 0, nanAfter = 0;
        float peak = 0.0f;
        const int nanEnd = int (fs * 5.0 / 6.0) + 2;
        for (int i = 0; i < total; ++i)
        {
            const float o = L[std::size_t (i)];
            if (! std::isfinite (o))
            {
                badSamples += std::isfinite (dryL[std::size_t (i)]);
                nanAfter += i > nanEnd;
            }
            else
                peak = std::max (peak, std::fabs (o));
        }
        CHECK (badSamples == 0 && nanAfter == 0, "fs %.0f: %d non-finite outputs from finite input, %d after the NaN segment", fs, badSamples, nanAfter);
        CHECK (peak < 1.0e6f, "fs %.0f: output peak %.3g out of bounds", fs, double (peak));
        std::printf ("  fs %6.0f: finite (except NaN/Inf dry samples passed through), peak |out| %.3g for |in| <= 1e4\n", fs, double (peak));
    }
}

// ---- S4 ----------------------------------------------------------------------------------------------------
void s4_decay()
{
    std::printf ("\n[S4] Decay calibration (T20 RT60, Damp 0)\n");
    double worst = 0.0;
    for (float rt : { 0.5f, 2.5f, 8.0f })
        for (float dim : { 2.0f, 3.0f })
            for (float size : { 50.0f, 100.0f, 200.0f })
            {
                const double m = measureRt60 (rt, dim, size, 0.0f, 0);
                worst = std::max (worst, std::abs (m / rt - 1.0));
                if (size == 100.0f)
                    std::printf ("  Decay %.1f s, %.0fD: measured %.2f s (Size 50/200 %%: %.2f / %.2f s)\n", double (rt), double (dim), m,
                                 measureRt60 (rt, dim, 50.0f, 0.0f, 0), measureRt60 (rt, dim, 200.0f, 0.0f, 0));
            }
    CHECK (worst < 0.08, "RT60 error %.1f %%", 100.0 * worst);
    std::printf ("  worst RT60 error %.1f %% over 18 settings\n", 100.0 * worst);

    const double lf0 = measureRt60 (3.0f, 2.0f, 100.0f, 0.0f, 1), hf0 = measureRt60 (3.0f, 2.0f, 100.0f, 0.0f, 2);
    const double lf1 = measureRt60 (3.0f, 2.0f, 100.0f, 100.0f, 1), hf1 = measureRt60 (3.0f, 2.0f, 100.0f, 100.0f, 2);
    CHECK (std::abs (hf0 / lf0 - 1.0) < 0.15, "Damp 0: HF %.2f vs LF %.2f s", hf0, lf0);
    const double lf4 = measureRt60 (3.0f, 2.0f, 100.0f, 40.0f, 1), hf4 = measureRt60 (3.0f, 2.0f, 100.0f, 40.0f, 2);
    // target RT60(5 kHz) = Decay * (1 - 0.95 Damp): 3.0 s, 1.86 s (Damp 40 %), 0.15 s (Damp 100 %)
    CHECK (std::abs (hf4 / 1.86 - 1.0) < 0.15, "Damp 40: 5 kHz decay %.2f s (want 1.86 s)", hf4);
    CHECK (hf1 < 0.3 && lf1 > 2.4, "Damp 100: 5 kHz %.2f s (want ~0.15 s), 300 Hz %.2f s", hf1, lf1);
    std::printf ("  Decay 3 s, RT60 at 300 Hz / 5 kHz: Damp 0 %% %.2f / %.2f s, Damp 40 %% %.2f / %.2f s (target 1.86), Damp 100 %% %.2f / %.2f s (target 0.15)\n",
                 lf0, hf0, lf4, hf4, lf1, hf1);
}

// ---- S5 ----------------------------------------------------------------------------------------------------
void s5_localization()
{
    std::printf ("\n[S5] 2D localization vs 3D delocalization (single-node kicks, 10-500 ms)\n");
    double pr2[3], pr3[3], r2[3], r3[3];
    const float hs[] = { 0.0f, 0.5f, 1.0f };
    for (int k = 0; k < 3; ++k)
    {
        kickStats (0.0f, hs[k], pr2[k], r2[k]);
        kickStats (1.0f, hs[k], pr3[k], r3[k]);
        std::printf ("  Disorder %3.0f %%: participation 2D %.3f  3D %.3f  (x%.2f)   return probability 2D %.3f  3D %.3f\n",
                     double (hs[k]) * 100.0, pr2[k], pr3[k], pr3[k] / pr2[k], r2[k], r3[k]);
    }
    CHECK (pr3[0] / pr2[0] < 1.3, "Disorder 0: geometry alone gives x%.2f", pr3[0] / pr2[0]);
    CHECK (pr3[1] / pr2[1] > 2.2 && pr3[2] / pr2[2] > 2.6, "2D/3D contrast too small: x%.2f, x%.2f", pr3[1] / pr2[1], pr3[2] / pr2[2]);
    CHECK (pr2[2] < 0.10 && r2[2] > r3[2] && r2[1] > r3[1], "2D at Disorder 100 %% not localized: PR %.3f", pr2[2]);
    CHECK (pr2[0] > pr2[1] && pr2[1] > pr2[2], "2D participation not monotonic in Disorder");

    // Dimension knob (via the quadratic coupling map) at the default Disorder 50 %.
    double prev = 0.0;
    bool monotonic = true;
    std::printf ("  Disorder 50 %%, participation vs Dimension:");
    for (float d : { 2.0f, 2.25f, 2.5f, 2.75f, 3.0f })
    {
        double pr, r;
        kickStats (params::couplingForDimension (d), 0.5f, pr, r);
        std::printf ("  %.2fD %.3f", double (d), pr);
        monotonic = monotonic && pr > prev;
        prev = pr;
    }
    std::printf ("\n");
    CHECK (monotonic, "participation not monotonic in Dimension");

    // Engine level, audible: a hard-left noise burst stays left on the localized 2D sheet, spreads in 3D.
    auto ild = [] (float dim, float dis) {
        auto e = makeEngine (48000.0, { { params::mix, 100.0f }, { params::dimension, dim }, { params::disorder, dis } });
        std::mt19937 rng (5);
        std::normal_distribution<float> g (0.0f, 1.0f);
        const std::size_t n = 96000;
        std::vector<float> L (n, 0.0f), R (n, 0.0f);
        for (std::size_t i = 0; i < 4800; ++i)
            L[i] = 0.1f * g (rng);
        e->process (L.data(), R.data(), int (n));
        double el = 0.0, er = 0.0;
        for (std::size_t i = 4800; i < n; ++i)
        {
            el += double (L[i]) * L[i];
            er += double (R[i]) * R[i];
        }
        return 10.0 * std::log10 (el / er);
    };
    const double i2 = ild (2.0f, 50.0f), i3 = ild (3.0f, 50.0f), i20 = ild (2.0f, 0.0f), i2h = ild (2.0f, 85.0f), i3h = ild (3.0f, 85.0f);
    CHECK (i2 > i3 + 1.5 && i2 > i20 + 1.0 && i2h > i3h + 3.0, "stereo spread: 2D %.1f dB, 3D %.1f dB, 2D clean %.1f dB", i2, i3, i20);
    std::printf ("  hard-left burst, wet L/R energy: Disorder 50 %% 2.00D %+.1f / 3.00D %+.1f dB, Disorder 85 %% %+.1f / %+.1f dB, clean 2.00D %+.1f dB\n",
                 i2, i3, i2h, i3h, i20);

    // Modal spread of the wet impulse response: disorder sparsifies (crystal), 3D re-densifies (delocalized cloud).
    const double m20 = modalSpread (2.0f, 0.0f), m30 = modalSpread (3.0f, 0.0f), m25 = modalSpread (2.0f, 50.0f), m35 = modalSpread (3.0f, 50.0f);
    const double m28 = modalSpread (2.0f, 85.0f), m38 = modalSpread (3.0f, 85.0f);
    CHECK (m25 < 0.75 * m20 && m28 < m25, "disorder does not sparsify the response: %.4f %.4f %.4f", m20, m25, m28);
    CHECK (m35 > 1.2 * m25 && m38 > 1.2 * m28, "3D does not densify the response: 50 %% %.4f vs %.4f, 85 %% %.4f vs %.4f", m25, m35, m28, m38);
    std::printf ("  bins holding 50 %% of the wet IR energy (200 Hz-8 kHz): Disorder 0 %% %.4f / %.4f, 50 %% %.4f / %.4f, 85 %% %.4f / %.4f  (2.00D / 3.00D)\n",
                 m20, m30, m25, m35, m28, m38);
}

// ---- S6 ----------------------------------------------------------------------------------------------------
void s6_blockInvariance()
{
    std::printf ("\n[S6] Block-size invariance\n");
    const double fs = 48000.0;
    const int total = 48000;
    std::mt19937 rng (61);
    std::normal_distribution<float> g (0.0f, 1.0f);
    std::vector<float> inL (static_cast<std::size_t> (total)), inR (static_cast<std::size_t> (total));
    for (int i = 0; i < total; ++i)
    {
        inL[std::size_t (i)] = 0.3f * g (rng);
        inR[std::size_t (i)] = 0.3f * g (rng);
    }
    struct Event { int at, index; float value; };
    const std::vector<Event> events { { 1000, params::dimension, 3.0f }, { 7000, params::size, 60.0f }, { 9000, params::disorder, 90.0f },
                                      { 15000, params::decayS, 0.4f }, { 20000, params::width, 150.0f }, { 22222, params::bypass, 1.0f },
                                      { 26000, params::bypass, 0.0f }, { 30000, params::size, 180.0f }, { 31000, params::mix, 80.0f },
                                      { 40000, params::outputDb, -9.0f }, { 41000, params::damp, 100.0f } };

    auto render = [&] (int mode, bool mono) {
        auto e = makeEngine (fs, {});
        std::vector<float> L = inL, R = inR;
        std::uniform_int_distribution<int> rb (1, 700);
        std::mt19937 brng (99);
        int pos = 0;
        std::size_t ev = 0;
        while (pos < total)
        {
            int n = mode == 0 ? 1 : (mode == 1 ? 3 : (mode == 2 ? 64 : (mode == 3 ? 512 : rb (brng))));
            n = std::min (n, total - pos);
            // split at events, exactly like DimensionalShatterProcessor::render
            int end = pos + n;
            while (pos < end)
            {
                while (ev < events.size() && events[ev].at <= pos)
                {
                    e->setParameter (events[ev].index, events[ev].value);
                    ++ev;
                }
                int next = end;
                if (ev < events.size())
                    next = std::min (next, std::max (pos + 1, events[ev].at));
                e->process (L.data() + pos, mono ? nullptr : R.data() + pos, next - pos);
                pos = next;
            }
        }
        L.insert (L.end(), R.begin(), R.end());
        return L;
    };

    for (bool mono : { false, true })
    {
        const auto ref = render (3, mono);
        int diffs = 0;
        for (int mode : { 0, 1, 2, 4 })
        {
            const auto out = render (mode, mono);
            diffs += std::memcmp (out.data(), ref.data(), out.size() * sizeof (float)) != 0;
        }
        CHECK (diffs == 0, "%s output depends on block size (%d of 4 renders differ)", mono ? "mono" : "stereo", diffs);
        std::printf ("  %s: block sizes 1 / 3 / 64 / 512 / random -> bit-identical\n", mono ? "mono  " : "stereo");
    }
}

// ---- S7 ----------------------------------------------------------------------------------------------------
void s7_bypassGain()
{
    std::printf ("\n[S7] Bypass, Mix, Output, tail\n");
    const double fs = 48000.0;
    std::mt19937 rng (71);
    std::normal_distribution<float> g (0.0f, 1.0f);
    const int n = 24000;
    std::vector<float> inL (static_cast<std::size_t> (n)), inR (static_cast<std::size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        inL[std::size_t (i)] = 0.4f * g (rng);
        inR[std::size_t (i)] = 0.4f * g (rng);
    }

    // Parameter bypass and host bypass with Output -6 dB: a linear 20 ms crossfade from the processed signal P to
    // the input, then bit-exact. P comes from an identical render without bypass.
    for (int hostMode = 0; hostMode < 2; ++hostMode)
    {
        auto ref = makeEngine (fs, { { params::outputDb, -6.0f }, { params::mix, 60.0f } });
        auto e = makeEngine (fs, { { params::outputDb, -6.0f }, { params::mix, 60.0f } });
        std::vector<float> PL = inL, PR = inR, L = inL, R = inR;
        ref->process (PL.data(), PR.data(), n);
        e->process (L.data(), R.data(), 4800); // running, wet tail building up
        if (hostMode)
            e->setHostBypassed (true);
        else
            e->setParameter (params::bypass, 1.0f);
        e->process (L.data() + 4800, R.data() + 4800, n - 4800);
        int diff = 0;
        for (int i = 4800 + 960; i < n; ++i)
            diff += L[std::size_t (i)] != inL[std::size_t (i)] || R[std::size_t (i)] != inR[std::size_t (i)];
        double fadeErr = 0.0;
        for (int i = 0; i < 4800 + 960; ++i)
        {
            const auto k = std::size_t (i);
            const double beta = i < 4800 ? 0.0 : std::min (1.0, double (i - 4800 + 1) / 960.0);
            fadeErr = std::max (fadeErr, std::abs (L[k] - (PL[k] + beta * (inL[k] - PL[k]))));
            fadeErr = std::max (fadeErr, std::abs (R[k] - (PR[k] + beta * (inR[k] - PR[k]))));
        }
        CHECK (diff == 0, "%s bypass: %d samples differ from the input after the fade", hostMode ? "host" : "parameter", diff);
        CHECK (fadeErr < 1.0e-5, "%s bypass fade deviates from a linear 20 ms crossfade by %.3g", hostMode ? "host" : "parameter", fadeErr);
    }
    std::printf ("  parameter and host bypass (Output -6 dB, Mix 60 %%): exact linear 20 ms crossfade, then bit-exact\n");

    {
        auto e = makeEngine (fs, { { params::mix, 0.0f } });
        std::vector<float> L = inL, R = inR;
        e->process (L.data(), R.data(), n);
        CHECK (L == inL && R == inR, "Mix 0 %%, Output 0 dB is not the dry signal");
        auto e2 = makeEngine (fs, { { params::mix, 0.0f }, { params::outputDb, -12.0f } });
        L = inL;
        R = inR;
        e2->process (L.data(), R.data(), n);
        double worst = 0.0;
        for (int i = 0; i < n; ++i)
            if (std::fabs (inL[std::size_t (i)]) > 0.01f)
                worst = std::max (worst, std::abs (db (std::fabs (L[std::size_t (i)] / inL[std::size_t (i)])) + 12.0));
        CHECK (worst < 1.0e-3, "Output -12 dB off by %.2g dB", worst);
        std::printf ("  Mix 0 %% == dry (bit-exact); Output -12 dB within %.1e dB\n", worst);

        // Mono: bypass bit-exact
        auto e3 = makeEngine (fs, { { params::bypass, 1.0f } });
        L = inL;
        e3->process (L.data(), nullptr, n);
        CHECK (L == inL, "mono settled bypass not bit-exact");
    }

    // Tail: Decay 0.5 s, the wet output is gone 1.25 x RT60 after the input stops (>= 60 dB down).
    {
        auto e = makeEngine (fs, { { params::mix, 100.0f }, { params::decayS, 0.5f } });
        std::vector<float> L (std::size_t (fs * 2.0), 0.0f), R = L;
        for (int i = 0; i < 4800; ++i)
            L[std::size_t (i)] = R[std::size_t (i)] = 0.5f * g (rng);
        e->process (L.data(), R.data(), int (L.size()));
        double early = 0.0, late = 0.0;
        for (int i = 4800; i < 4800 + 2400; ++i)
            early = std::max (early, double (std::fabs (L[std::size_t (i)])));
        const int tail = e->tailSamples();
        for (std::size_t i = std::size_t (4800 + tail); i < L.size(); ++i)
            late = std::max (late, double (std::fabs (L[i])));
        CHECK (db (late / early) < -60.0, "tail after %d samples only %.1f dB down", tail, db (late / early));
        std::printf ("  tail: %.1f dB down %d samples (1.25 x Decay) after the input stops\n", db (late / early), tail);
    }
}

// ---- S8 ----------------------------------------------------------------------------------------------------
void s8_telemetry()
{
    std::printf ("\n[S8] Telemetry frames + GUI consumer\n");
    const double fs = 48000.0;
    auto e = makeEngine (fs, { { params::dimension, 2.0f }, { params::disorder, 80.0f } });
    MeteringSnapshot meters;
    e->setMeteringSnapshot (&meters);
    ShatterTelemetryConsumer consumer;

    std::mt19937 rng (81);
    std::normal_distribution<float> g (0.0f, 1.0f);
    const int total = 48000;
    std::vector<float> L (static_cast<std::size_t> (total)), R (static_cast<std::size_t> (total));
    for (int i = 0; i < total; ++i)
        L[std::size_t (i)] = R[std::size_t (i)] = i < 24000 ? 0.25f * g (rng) : 0.0f;

    int pos = 0, frames = 0, bad = 0;
    std::uint32_t lastSeq = 0;
    double now = 0.0;
    std::uniform_int_distribution<int> rb (1, 1500);
    ShatterTelemetryConsumer::View lastView;
    while (pos < total)
    {
        const int n = std::min (total - pos, rb (rng));
        e->process (L.data() + pos, R.data() + pos, n);
        pos += n;
        // drain directly (as a test) every other call, through the consumer otherwise
        now += double (n) / fs;
        const int popped = consumer.tick (e->telemetry(), &meters, now);
        frames += popped;
        const auto& v = consumer.getView();
        if (popped > 0)
        {
            const auto& f = v.frame;
            bad += f.sequence <= lastSeq;
            lastSeq = f.sequence;
            float mx = 0.0f;
            for (float x : f.nodeLevel)
            {
                bad += ! (x >= 0.0f && x <= 1.0f);
                mx = std::max (mx, x);
            }
            const bool sound = f.meshEnergyDb > -100.0f;
            bad += sound && std::abs (mx - 1.0f) > 1e-6f;
            bad += ! (f.participation >= 0.0f && f.participation <= 1.0f) || ! (f.localization >= 0.0f && f.localization <= 1.0f);
            bad += sound && std::abs (f.activeNodes - f.participation * 144.0f) > 1e-3f;
            bad += ! (f.centroidI >= 0.0f && f.centroidI <= 11.0f && f.centroidJ >= 0.0f && f.centroidJ <= 11.0f && f.centroidZ >= 0.0f && f.centroidZ <= 3.0f);
            bad += f.sampleRate != 48000.0f || std::abs (f.meshRate - 48000.0f) > 1.0f || f.bypassed != 0;
            bad += std::abs (f.dimension - 2.0f) > 1e-6f || std::abs (f.disorder - 0.8f) > 1e-5f;
            lastView = v;
        }
    }
    CHECK (frames == total / int (kFrameSamples), "%d frames for %d samples (want %d)", frames, total, total / int (kFrameSamples));
    CHECK (bad == 0, "%d telemetry field violations", bad);
    std::printf ("  %d frames / %d samples with random blocks, fields in range, nodeLevel peak = 1\n", frames, total);
    std::printf ("  2.00D 80 %% noise: participation %.3f, localization %.3f, %.1f active nodes, centroid (%.1f, %.1f, z %.1f)\n",
                 double (lastView.frame.participation), double (lastView.frame.localization), double (lastView.frame.activeNodes),
                 double (lastView.frame.centroidI), double (lastView.frame.centroidJ), double (lastView.frame.centroidZ));

    // Peak accumulation and live timeout.
    {
        ShatterTelemetryConsumer c;
        ShatterEngine::TelemetryRing ring;
        ShatterTelemetryFrame f;
        f.sequence = 1;
        f.inputPeak = 0.5f;
        f.nodeLevel.fill (1.0f);
        ring.tryPush (f);
        f.sequence = 2;
        f.inputPeak = 0.2f;
        ring.tryPush (f);
        c.tick (ring, nullptr, 1.0);
        CHECK (c.getView().frame.inputPeak == 0.5f && c.getView().frame.sequence == 2 && c.getView().live, "peak accumulation");
        c.tick (ring, nullptr, 1.1);
        CHECK (c.getView().live, "live after 0.1 s");
        for (int i = 0; i < 60; ++i)
            c.tick (ring, nullptr, 1.3 + i / 60.0);
        CHECK (! c.getView().live && c.getView().frame.inputPeak == 0.0f && c.getView().frame.nodeLevel[0] == 0.0f, "live timeout / lattice fade");
        ring.tryPush (f);
        c.discardPending (ring);
        CHECK (c.tick (ring, nullptr, 3.0) == 0, "discardPending left frames");
    }
    // Metering snapshot.
    CHECK (meters.activeVoiceOrModeCount.load() <= 144u, "active nodes metering");
    std::printf ("  consumer: peak accumulation, 250 ms live timeout + lattice fade, discardPending\n");
}

// ---- S9 ----------------------------------------------------------------------------------------------------
void s9_params()
{
    std::printf ("\n[S9] Parameter contract\n");
    std::set<std::string> ids;
    int bad = 0;
    for (int i = 0; i < params::count; ++i)
    {
        const auto& s = params::spec (i);
        bad += s.hostId != std::uint32_t (i + 1);
        bad += ! ids.insert (s.id).second;
        bad += ! (s.defaultValue >= s.minValue && s.defaultValue <= s.maxValue);
        for (float frac : { 0.0f, 0.13f, 0.5f, 0.77f, 1.0f })
        {
            const float v = params::legalise (i, s.minValue + frac * (s.maxValue - s.minValue));
            float back = -1.0f;
            const bool ok = params::parseValue (i, params::formatValue (i, v), back);
            const float tol = s.format == params::Format::percent ? 0.51f : (s.format == params::Format::db ? 0.051f : (s.format == params::Format::seconds ? 0.051f : 0.0051f));
            bad += ! ok || std::abs (back - v) > tol;
        }
    }
    CHECK (bad == 0, "%d contract / text round-trip failures", bad);
    CHECK (params::spec (params::bypass).hostId == 9 && params::spec (params::outputDb).hostId == 8, "bypass/output HostIDs");

    float v = 0.0f;
    bool ok = params::parseValue (params::decayS, "350 ms", v) && std::abs (v - 0.35f) < 1e-6f;
    ok = ok && params::parseValue (params::dimension, "3D", v) && v == 3.0f;
    ok = ok && params::parseValue (params::dimension, "2.4D", v) && std::abs (v - 2.4f) < 1e-6f;
    ok = ok && params::parseValue (params::bypass, "On", v) && v == 1.0f;
    ok = ok && params::parseValue (params::size, "500", v) && v == 200.0f;
    ok = ok && ! params::parseValue (params::mix, "abc", v);
    CHECK (ok, "special parse cases");
    CHECK (params::formatValue (params::dimension, 2.5f) == "2.50D" && params::formatValue (params::decayS, 12.0f) == "12.0 s"
               && params::formatValue (params::decayS, 2.5f) == "2.50 s" && params::formatValue (params::disorder, 50.0f) == "50%",
           "display text");

    const double skD = params::skewFactor (params::spec (params::decayS));
    const double skS = params::skewFactor (params::spec (params::size));
    const double midD = 0.2 + 11.8 * std::pow (0.5, 1.0 / skD), midS = 50.0 + 150.0 * std::pow (0.5, 1.0 / skS);
    CHECK (std::abs (midD - 1.5492) < 1e-3 && std::abs (midS - 100.0) < 1e-3, "skew centres %.4f s / %.3f %%", midD, midS);
    CHECK (params::couplingForDimension (2.0f) == 0.0f && params::couplingForDimension (3.0f) == 1.0f
               && std::abs (params::couplingForDimension (2.5f) - 0.25f) < 1e-7f && params::couplingForDimension (9.0f) == 1.0f,
           "Dimension -> coupling map");
    std::printf ("  HostIDs 1-9, unique IDs, text round trips, skew centres %.4f s (Decay) / %.1f %% (Size), g = (D - 2)^2\n", midD, midS);
}

// ---- S10 ---------------------------------------------------------------------------------------------------
void s10_realtime()
{
    std::printf ("\n[S10] Real-time safety + lifecycle\n");
    auto e = std::make_unique<ShatterEngine>();
    std::vector<float> L (4096, 0.25f), R (4096, -0.25f);
    const auto before = L;
    e->process (L.data(), R.data(), 4096);
    CHECK (L == before, "unprepared engine must pass audio through untouched");

    e->prepare (48000.0);
    std::mt19937 rng (101);
    std::uniform_real_distribution<float> u01 (0.0f, 1.0f);
    std::normal_distribution<float> g (0.0f, 1.0f);
    for (auto& x : L)
        x = 0.3f * g (rng);
    gAudioAllocs = 0;
    {
        AudioScope scope;
        for (int b = 0; b < 2000; ++b)
        {
            for (int k = 0; k < params::count; ++k)
            {
                const auto& s = params::spec (k);
                e->setParameter (k, s.minValue + u01 (rng) * (s.maxValue - s.minValue));
            }
            e->setHostBypassed ((b % 97) == 0);
            e->process (L.data(), R.data(), 1 + (b * 37) % 512);
        }
    }
    CHECK (gAudioAllocs.load() == 0, "%ld allocations on the audio thread", gAudioAllocs.load());

    for (double fs : { 44100.0, 96000.0, 48000.0 })
    {
        e->prepare (fs);
        e->process (L.data(), R.data(), 4096);
        CHECK (allFinite (L) && allFinite (R), "after re-prepare at %.0f", fs);
    }
    std::printf ("  0 allocations in 2000 automated process() calls; unprepared pass-through; re-prepare 44.1/96/48 kHz\n");
}

// ---- S11 ---------------------------------------------------------------------------------------------------
void s11_cpu()
{
    std::printf ("\n[S11] CPU benchmark (stereo, 512-sample blocks, 3 x 5 s each)\n");
    struct Case { double fs; float size; float dim; };
    for (const Case c : { Case { 48000.0, 100.0f, 2.0f }, Case { 48000.0, 100.0f, 3.0f }, Case { 48000.0, 50.0f, 3.0f },
                          Case { 48000.0, 200.0f, 3.0f }, Case { 44100.0, 100.0f, 3.0f }, Case { 96000.0, 100.0f, 3.0f } })
    {
        auto e = makeEngine (c.fs, { { params::size, c.size }, { params::dimension, c.dim }, { params::disorder, 60.0f }, { params::mix, 40.0f } });
        std::mt19937 rng (111);
        std::normal_distribution<float> g (0.0f, 1.0f);
        std::vector<float> L (512), R (512);
        double best = 1e9;
        for (int rep = 0; rep < 3; ++rep)
        {
            const int blocks = int (c.fs * 5.0 / 512.0);
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < 512; ++i)
                {
                    L[std::size_t (i)] = 0.1f * g (rng);
                    R[std::size_t (i)] = 0.1f * g (rng);
                }
                e->process (L.data(), R.data(), 512);
            }
            const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            best = std::min (best, sec / (blocks * 512.0 / c.fs));
        }
        std::printf ("  %6.0f Hz, Size %3.0f %%, %.0fD: %.2f %% of one core (incl. noise generation)\n", c.fs, double (c.size), double (c.dim), 100.0 * best);
        if (c.fs == 48000.0 && c.size == 100.0f)
            CHECK (best < 0.02, "CPU %.2f %% >= 2 %%", 100.0 * best);
    }
}

} // namespace

int main (int argc, char** argv)
{
    const sousa::test::SectionFilter run { argc, argv };
    if (run ("S1")) s1_topology();
    if (run ("S2")) s2_passivity();
    if (run ("S3")) s3_robustness();
    if (run ("S4")) s4_decay();
    if (run ("S5")) s5_localization();
    if (run ("S6")) s6_blockInvariance();
    if (run ("S7")) s7_bypassGain();
    if (run ("S8")) s8_telemetry();
    if (run ("S9")) s9_params();
    if (run ("S10")) s10_realtime();
    if (run ("S11")) s11_cpu();
    return sousa::test::summarise();
}
