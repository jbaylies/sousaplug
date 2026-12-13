// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DIMENSIONAL SHATTER · 03 · Family 261 — 144-junction 2D <-> 3D Digital Waveguide Mesh (T-011). Framework-free.
//
// Topology (one node set, two lattices):
//   node n = x + 6 y + 36 z,  x, y in 0..5, z in 0..3 (z = stacking position in the 3D volume)
//   3D view: 6 x 6 x 4 box, open (reflecting) faces, up to 6 neighbours.
//   2D view: 12 x 12 sheet, open edges, up to 4 neighbours. Stack layer z holds sheet quadrant q = z ^ (z >> 1)
//            (Gray order 0,1,3,2: the sheet folded twice like a map), sheet coordinates
//            i = x + 6 (q & 1), j = y + 6 (q >> 1).
//   The 240 in-quadrant edges exist in both lattices (admittance 1). The 24 sheet seams cut by the fold have
//   admittance 1 - g; the 108 interlayer edges have admittance g in [0, 1], g = (Dimension - 2)^2.
//   Ports: 0 x-, 1 x+, 2 y-, 3 y+, 4 z-, 5 z+ (sheet seams use the x / y port of their 2D direction, which is
//   always a free face of the 3D box). Every undirected edge is a bidirectional waveguide of prime length
//   17..103 mesh samples (fixed seed).
//
// Junction (power-normalised waves a_k = sqrt(Y_k) p_k^+, u_k = sqrt(Y_k)):
//   P   = 2 (sum_k u_k a_k + u_s a_s) / (sum_k Y_k + Y_s)          node pressure
//   b_k = P u_k - a_k,  b_s = P u_s - a_s                          i.e.  b = S a,  S = (2/|u|^2) u u^T - I
//   S is a Householder reflection: orthogonal for EVERY non-negative admittance vector, so the junction conserves
//   the energy of the normalised waves exactly, whether the admittances are frozen or change every block.
// Disorder: each node carries an open-terminated stub (round trip M_x = 16..47 mesh samples) of admittance
//   Y_s(x) = h * kStubAdmittance * (1 + w_x) / 2  >= 0,     w_x ~ Uniform(-1, 1), fixed seed,  h = Disorder.
//   The affine map keeps every stub admittance non-negative for all h in [0, 1] (and it is clamped to >= 0 before
//   the square root). A signed Y_s = h w_x, as in the original sketch, would give sum Y < 0 at some sites: an
//   active junction with |S| > 1 that blows up. The open stub acts as the site potential j Y_s tan(w M_x / 2): a
//   random scatterer at every frequency, the waveguide analogue of v_x in H_v.
// Losses, on every outgoing wave before it enters its delay line (stubs included):
//   HF damping  y[t] = (1 - a) b[t] + a b[t-1],  a in [0, 1/2]      (2-tap FIR: unity DC, |H|^2 = 1 - 2a(1-a)(1-cos w);
//               a is solved per line length so that 5 kHz decays in Decay * (1 - 0.95 Damp))
//   decay       out[t] = g_L y[t],  g_L = 10^(-3 L / (RT60 fm)) < 1  (L = line length, fm = mesh rate)
//   The FIR is passive with storage a * b[t-1]^2:  y^2 + a b^2 <= b^2 + a s^2  for 0 <= a <= 1 (Jensen). When a
//   block raises a, the stored b[t-1] is rescaled by sqrt(a_old / a_new) so the storage never grows.
// Therefore, with no input, the energy
//   E = sum(delay-line samples in flight ^ 2) + sum(a * FIR state ^ 2)
// never increases from one tick to the next, for ANY trajectory of Dimension, Disorder, Decay, Damp or Size, and
// it decays strictly because every g_L < 1 (RT60 <= 12 s). No delay length changes at run time (Size resamples the
// mesh clock in ShatterEngine), so there is no time-varying-delay energy pumping either.
// Validated in tests/dsp/shatter_validation.cpp (S1 junction orthogonality, S2 energy monotonicity under
// adversarial automation, S3 extreme input).
//
// Block processing: every edge and stub is >= 16 samples long, so a 16-tick block has no feedback inside it.
// Each port reads 16 contiguous samples from its partner's line and writes 16 contiguous samples to its own line
// (lines carry a 16-sample mirror so reads never wrap). All arithmetic is vectorisable over the 16 ticks.
//
// Real-time: prepare() allocates; processBlock() and updateCoefficients() allocate nothing and take no locks.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sousa::shatter
{

inline constexpr int kSide = 6;                         ///< 3D box: 6 x 6 x 4
inline constexpr int kLayers = 4;
inline constexpr int kNodes = kSide * kSide * kLayers;  ///< 144
inline constexpr int kSheetSide = 12;                   ///< 2D sheet: 12 x 12
inline constexpr int kPorts = 6;
inline constexpr int kSlots = kPorts * kNodes;          ///< 864, slot = port * kNodes + node
inline constexpr int kBlock = 16;                       ///< mesh ticks per block (< shortest line)
inline constexpr int kLineSize = 128;                   ///< ring length (power of two >= longest edge + kBlock)
inline constexpr int kLineStride = kLineSize + kBlock;  ///< + mirror of the first block
inline constexpr int kStubSize = 64;
inline constexpr int kStubStride = kStubSize + kBlock;
inline constexpr int kMinLength = 17;
inline constexpr int kMinStub = 16, kMaxStub = 47;
inline constexpr double kDesignRate = 48000.0;          ///< mesh rate at Size 100 %

/// Stub admittance at Disorder 100 % for w_x = +1 (a lattice edge has admittance 1).
inline constexpr float kStubAdmittance = 12.0f;

/// Damp sets the decay time at this frequency: RT60(5 kHz) = Decay * (1 - 0.95 Damp).
inline constexpr double kDampReferenceHz = 5000.0;

enum class EdgeClass : std::uint8_t
{
    none = 0,   ///< free face
    common,     ///< in both lattices, Y = 1
    sheet,      ///< 2D seam only, Y = 1 - g
    volume      ///< 3D interlayer only, Y = g
};

struct NodeCoords
{
    int x, y, z;   ///< 3D box
    int i, j;      ///< 2D sheet
};

inline constexpr NodeCoords nodeCoords (int n) noexcept
{
    const int x = n % kSide, y = (n / kSide) % kSide, z = n / (kSide * kSide);
    const int q = z ^ (z >> 1);
    return { x, y, z, x + kSide * (q & 1), y + kSide * (q >> 1) };
}

/// Node at sheet coordinates (i, j).
inline constexpr int nodeAtSheet (int i, int j) noexcept
{
    const int q = (i / kSide) | ((j / kSide) << 1);
    const int z = q ^ (q >> 1); // 2-bit Gray code is its own inverse
    return (i % kSide) + kSide * (j % kSide) + kSide * kSide * z;
}

/// Deterministic PRNG (splitmix64): every instance on every platform builds the identical mesh.
struct SplitMix
{
    std::uint64_t state;
    std::uint64_t next() noexcept
    {
        std::uint64_t z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    double uniform() noexcept { return double (next() >> 11) * (1.0 / 9007199254740992.0); } ///< [0, 1)
};

/// Static mesh description, a pure function of the fixed seed.
struct Topology
{
    std::array<EdgeClass, kSlots> edgeClass {};
    std::array<std::int16_t, kSlots> partner {};    ///< slot at the other end of the edge (itself when unused)
    std::array<std::uint8_t, kSlots> length {};     ///< edge length in mesh samples (0 when unused)
    std::array<std::uint8_t, kNodes> stubLength {}; ///< stub round trip M_x
    std::array<float, kNodes> stubWeight {};        ///< (1 + w_x) / 2 in [0, 1]
    std::array<float, kNodes> inL {}, inR {}, outL {}, outR {};
    int numCommon = 0, numSheet = 0, numVolume = 0;

    static constexpr int kSourcesPerChannel = 3;
    static constexpr int kSourcesL[kSourcesPerChannel][2] { { 2, 2 }, { 4, 6 }, { 1, 9 } };   ///< sheet (i, j)
    static constexpr int kSourcesR[kSourcesPerChannel][2] { { 9, 9 }, { 7, 5 }, { 10, 2 } };

    static constexpr std::array<std::uint8_t, 21> kPrimes { 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61, 67, 71, 73, 79, 83, 89, 97, 101, 103 };

    Topology()
    {
        for (int s = 0; s < kSlots; ++s)
        {
            edgeClass[std::size_t (s)] = EdgeClass::none;
            partner[std::size_t (s)] = std::int16_t (s);
            length[std::size_t (s)] = 0;
        }

        SplitMix rng { 0x5ea703d15ba77e12ull };
        auto connect = [&] (int nodeA, int portA, int nodeB, int portB, EdgeClass cls)
        {
            const auto sa = std::size_t (portA * kNodes + nodeA), sb = std::size_t (portB * kNodes + nodeB);
            if (edgeClass[sa] != EdgeClass::none)
            {
                edgeClass[sa] = edgeClass[sb] = EdgeClass::common; // the second lattice names the same edge
                return;
            }
            const auto len = kPrimes[std::size_t (rng.next() % kPrimes.size())];
            edgeClass[sa] = edgeClass[sb] = cls;
            partner[sa] = std::int16_t (sb);
            partner[sb] = std::int16_t (sa);
            length[sa] = length[sb] = len;
        };

        // 2D sheet edges first (provisionally `sheet`), then the 3D box (edges it shares become `common`).
        for (int j = 0; j < kSheetSide; ++j)
            for (int i = 0; i < kSheetSide; ++i)
            {
                if (i + 1 < kSheetSide)
                    connect (nodeAtSheet (i, j), 1, nodeAtSheet (i + 1, j), 0, EdgeClass::sheet);
                if (j + 1 < kSheetSide)
                    connect (nodeAtSheet (i, j), 3, nodeAtSheet (i, j + 1), 2, EdgeClass::sheet);
            }
        for (int n = 0; n < kNodes; ++n)
        {
            const auto c = nodeCoords (n);
            if (c.x + 1 < kSide)
                connect (n, 1, n + 1, 0, EdgeClass::volume);
            if (c.y + 1 < kSide)
                connect (n, 3, n + kSide, 2, EdgeClass::volume);
            if (c.z + 1 < kLayers)
                connect (n, 5, n + kSide * kSide, 4, EdgeClass::volume);
        }

        for (int s = 0; s < kSlots; ++s)
        {
            if (partner[std::size_t (s)] < s)
                continue; // each undirected edge once
            switch (edgeClass[std::size_t (s)])
            {
                case EdgeClass::common: ++numCommon; break;
                case EdgeClass::sheet:  ++numSheet; break;
                case EdgeClass::volume: ++numVolume; break;
                case EdgeClass::none:   break;
            }
        }

        // Site disorder realisation.
        for (int n = 0; n < kNodes; ++n)
        {
            const double w = 2.0 * rng.uniform() - 1.0; // w_x ~ U(-1, 1)
            stubWeight[std::size_t (n)] = float (0.5 * (1.0 + w));
            stubLength[std::size_t (n)] = std::uint8_t (kMinStub + int (rng.next() % std::uint64_t (kMaxStub - kMinStub + 1)));
        }

        // Stereo injection: three source points per channel on the sheet (left half for L, right half for R; they
        // land in different layers of the folded box), alternating signs, unit total power per channel. Point
        // sources are what make the dimension audible: on the localized 2D sheet a source only excites the modes
        // living near it (sparse, ringing islands that stay on their side of the stereo field); in 3D the extended
        // modes reach it from everywhere (denser, spreading). T-011 report §3.
        // Pickup: every node, equal-power pan across the sheet columns (i), with independent random signs per
        // channel so the wet L/R are decorrelated. The pickup reads the pressure before injection: no dry copy.
        for (int k = 0; k < kSourcesPerChannel; ++k)
        {
            const float w = float ((k & 1) ? -1.0 : 1.0) / std::sqrt (float (kSourcesPerChannel));
            inL[std::size_t (nodeAtSheet (kSourcesL[k][0], kSourcesL[k][1]))] = w;
            inR[std::size_t (nodeAtSheet (kSourcesR[k][0], kSourcesR[k][1]))] = -w;
        }
        double sum = 0.0;
        for (int n = 0; n < kNodes; ++n)
        {
            const auto c = nodeCoords (n);
            const double pan = 0.5 * 3.14159265358979323846 * (double (c.i) + 0.5) / double (kSheetSide);
            const double sL = (rng.next() & 1) ? 1.0 : -1.0;
            const double sR = (rng.next() & 1) ? 1.0 : -1.0;
            outL[std::size_t (n)] = float (sL * std::cos (pan));
            outR[std::size_t (n)] = float (sR * std::sin (pan));
            sum += std::cos (pan) * std::cos (pan);
        }
        const float norm = float (1.0 / std::sqrt (sum)); // sum cos^2 == sum sin^2 by symmetry
        for (int n = 0; n < kNodes; ++n)
        {
            outL[std::size_t (n)] *= norm;
            outR[std::size_t (n)] *= norm;
        }
    }
};

inline const Topology& topology()
{
    static const Topology t;
    return t;
}

/// Mesh-level parameters (already smoothed by the engine).
struct MeshParams
{
    float coupling = 0.0f;     ///< g in 0..1 (the engine maps Dimension D to g = (D - 2)^2)
    float disorder = 0.0f;     ///< h, 0..1
    float rt60 = 2.5f;         ///< seconds, low-frequency decay
    float damp = 0.4f;         ///< 0..1: decay time at kDampReferenceHz = rt60 * (1 - 0.95 damp)
    double meshRate = kDesignRate;
};

class WaveguideMesh
{
public:
    /// Allocates the delay lines (message thread).
    void prepare()
    {
        lineStore.assign (std::size_t (kSlots) * kLineStride + 16, 0.0f);
        stubStore.assign (std::size_t (kNodes) * kStubStride + 16, 0.0f);
        lines = align64 (lineStore.data());
        stubs = align64 (stubStore.data());
        reset();
        coefficientsValid = false;
        updateCoefficients (MeshParams {});
    }

    void reset() noexcept
    {
        std::fill (lineStore.begin(), lineStore.end(), 0.0f);
        std::fill (stubStore.begin(), stubStore.end(), 0.0f);
        firState.fill (0.0f);
        stubFirState.fill (0.0f);
        energy.fill (0.0f);
        writePos = 0;
        pendingKickNode = -1;
    }

    /// Recompute admittances, junction normalisation and losses. Cheap when nothing changed; call between blocks.
    void updateCoefficients (const MeshParams& p) noexcept
    {
        const auto& t = topology();
        const float g = std::clamp (std::isfinite (p.coupling) ? p.coupling : 0.0f, 0.0f, 1.0f);
        const float h = std::clamp (std::isfinite (p.disorder) ? p.disorder : 0.0f, 0.0f, 1.0f);

        if (! coefficientsValid || g != current.coupling || h != current.disorder)
        {
            const float uSheet = std::sqrt (1.0f - g), uVolume = std::sqrt (g);
            for (int s = 0; s < kSlots; ++s)
            {
                float u = 0.0f;
                switch (t.edgeClass[std::size_t (s)])
                {
                    case EdgeClass::common: u = 1.0f; break;
                    case EdgeClass::sheet:  u = uSheet; break;
                    case EdgeClass::volume: u = uVolume; break;
                    case EdgeClass::none:   break;
                }
                adm[std::size_t (s)] = u;
            }
            for (int n = 0; n < kNodes; ++n)
            {
                const float ys = std::max (0.0f, h * kStubAdmittance * t.stubWeight[std::size_t (n)]); // >= 0, always
                stubAdm[std::size_t (n)] = std::sqrt (ys);
                float total = ys;
                for (int k = 0; k < kPorts; ++k)
                {
                    const float u = adm[std::size_t (k * kNodes + n)];
                    total += u * u;
                }
                // Every node keeps >= 2 in-quadrant (common) edges, so total >= 2; guard anyway.
                twoOverY[std::size_t (n)] = total > 1.0e-6f ? 2.0f / total : 0.0f;
            }
        }

        if (! coefficientsValid || p.rt60 != current.rt60 || p.damp != current.damp || p.meshRate != current.meshRate)
        {
            const double rt = std::clamp (std::isfinite (p.rt60) ? double (p.rt60) : 2.5, 0.05, 60.0);
            const double rtHf = rt * (1.0 - 0.95 * std::clamp (std::isfinite (p.damp) ? double (p.damp) : 0.0, 0.0, 1.0));
            const double fm = std::isfinite (p.meshRate) ? std::max (1000.0, p.meshRate) : kDesignRate;
            const double perSampleDc = -3.0 * 2.302585092994046 / (rt * fm);   // ln gain per mesh sample
            const double perSampleHf = -3.0 * 2.302585092994046 / (rtHf * fm);
            // |H(w)|^2 = 1 - 2 a (1 - a) (1 - cos w) for the 2-tap FIR. Solve for a at the reference frequency so
            // that kDampReferenceHz decays in rtHf; a (1 - a) <= 1/4 caps it at a = 1/2 (zero at Nyquist).
            const double oneMinusCos = 1.0 - std::cos (2.0 * 3.14159265358979323846 * std::min (kDampReferenceHz, 0.45 * fm) / fm);
            auto lossFor = [&] (int len, float& gain, float& coeff)
            {
                const double gDc = std::exp (perSampleDc * len);
                const double r = std::exp ((perSampleHf - perSampleDc) * len); // wanted |H(w_ref)|, in (0, 1]
                const double prod = std::clamp ((1.0 - r * r) / (2.0 * oneMinusCos), 0.0, 0.25);
                gain = float (gDc);
                coeff = float (0.5 - std::sqrt (0.25 - prod)); // smaller root of a (1 - a) = prod, in [0, 1/2]
            };
            for (const auto len : Topology::kPrimes)
                lossFor (len, lenGain[len], lenCoeff[len]);
            for (int len = kMinStub; len <= kMaxStub; ++len)
                lossFor (len, lenGain[std::size_t (len)], lenCoeff[std::size_t (len)]);

            for (int s = 0; s < kSlots; ++s)
            {
                const auto len = t.length[std::size_t (s)];
                setLoss (lineGain[std::size_t (s)], lineCoeff[std::size_t (s)], firState[std::size_t (s)], lenGain[len], lenCoeff[len]);
            }
            for (int n = 0; n < kNodes; ++n)
            {
                const auto len = t.stubLength[std::size_t (n)];
                setLoss (stubGain[std::size_t (n)], stubCoeff[std::size_t (n)], stubFirState[std::size_t (n)], lenGain[len], lenCoeff[len]);
            }
        }

        current = p;
        current.coupling = g;
        current.disorder = h;
        coefficientsValid = true;
    }

    /// One block of kBlock mesh ticks. xL/xR: mesh-rate input (injected at every node, pan-weighted, random signs).
    /// yL/yR: pan-weighted node pressures measured BEFORE each tick's injection (the wet path has no direct copy
    /// of the input). Accumulates per-node pressure^2 into nodeEnergy().
    void processBlock (const float* xL, const float* xR, float* yL, float* yR) noexcept
    {
        const auto& t = topology();
        const int w0 = writePos; // multiple of kBlock

        float accL[kBlock] {}, accR[kBlock] {};
        float a[kPorts][kBlock];
        float stubIn[kBlock], pressure[kBlock], drive[kBlock], b[kBlock + 1];

        for (int n = 0; n < kNodes; ++n)
        {
            const auto nn = std::size_t (n);

            // Gather 16 incoming samples per connected port, and the stub's return.
            float sum[kBlock] {};
            for (int k = 0; k < kPorts; ++k)
            {
                const auto s = std::size_t (k * kNodes + n);
                const int len = t.length[s];
                if (len == 0)
                    continue;
                const float* src = lines + std::size_t (t.partner[s]) * kLineStride + ((w0 - len) & (kLineSize - 1));
                const float u = adm[s];
                for (int i = 0; i < kBlock; ++i)
                {
                    a[k][i] = src[i];
                    sum[i] += u * src[i];
                }
            }
            {
                const float* src = stubs + nn * kStubStride + ((w0 - t.stubLength[nn]) & (kStubSize - 1));
                const float us = stubAdm[nn];
                for (int i = 0; i < kBlock; ++i)
                {
                    stubIn[i] = src[i];
                    sum[i] += us * src[i];
                }
            }

            // Pressure, pickup, energy, injection.
            const float tY = twoOverY[nn], oL = t.outL[nn], oR = t.outR[nn], iL = t.inL[nn], iR = t.inR[nn];
            float e = 0.0f;
            for (int i = 0; i < kBlock; ++i)
            {
                const float pr = sum[i] * tY;
                pressure[i] = pr;
                accL[i] += oL * pr;
                accR[i] += oR * pr;
                e += pr * pr;
                drive[i] = pr + iL * xL[i] + iR * xR[i];
            }
            energy[nn] += e;
            if (pendingKickNode == n)
            {
                drive[0] += pendingKick;
                pendingKickNode = -1;
            }

            // Scatter: b = P u - a, damping FIR, decay gain, write 16 samples (+ mirror).
            for (int k = 0; k < kPorts; ++k)
            {
                const auto s = std::size_t (k * kNodes + n);
                if (t.length[s] == 0)
                    continue;
                const float u = adm[s];
                b[0] = firState[s];
                for (int i = 0; i < kBlock; ++i)
                    b[i + 1] = drive[i] * u - a[k][i];
                firState[s] = b[kBlock];
                writeLine (lines + s * kLineStride, kLineSize, w0, b, lineCoeff[s], lineGain[s]);
            }
            {
                const float us = stubAdm[nn];
                b[0] = stubFirState[nn];
                for (int i = 0; i < kBlock; ++i)
                    b[i + 1] = drive[i] * us - stubIn[i];
                stubFirState[nn] = b[kBlock];
                writeLine (stubs + nn * kStubStride, kStubSize, w0, b, stubCoeff[nn], stubGain[nn]);
            }
        }

        std::memcpy (yL, accL, sizeof (accL));
        std::memcpy (yR, accR, sizeof (accR));
        writePos = (w0 + kBlock) & 0x3fffffff;
    }

    //==============================================================================
    /// Per-node sum of pressure^2 since the last clearEnergy() (telemetry).
    const std::array<float, kNodes>& nodeEnergy() const noexcept { return energy; }
    void clearEnergy() noexcept { energy.fill (0.0f); }

    /// Add `amplitude` to one node's injected pressure at the first tick of the next block (tests / analysis).
    void kickNode (int node, float amplitude) noexcept
    {
        pendingKickNode = node;
        pendingKick = amplitude;
    }

    /// Passivity storage function E (see header): every sample in flight in a delay line or stub plus the
    /// damping-FIR storage a * state^2. Tests and diagnostics only, O(total delay).
    double storedEnergy() const noexcept
    {
        const auto& t = topology();
        double e = 0.0;
        for (int s = 0; s < kSlots; ++s)
        {
            const int len = t.length[std::size_t (s)];
            for (int d = 1; d <= len; ++d) // written at writePos - d, read by the partner within the next len ticks
            {
                const double v = lines[std::size_t (s) * kLineStride + std::size_t ((writePos - d) & (kLineSize - 1))];
                e += v * v;
            }
            e += double (lineCoeff[std::size_t (s)]) * firState[std::size_t (s)] * firState[std::size_t (s)];
        }
        for (int n = 0; n < kNodes; ++n)
        {
            for (int d = 1; d <= t.stubLength[std::size_t (n)]; ++d)
            {
                const double v = stubs[std::size_t (n) * kStubStride + std::size_t ((writePos - d) & (kStubSize - 1))];
                e += v * v;
            }
            e += double (stubCoeff[std::size_t (n)]) * stubFirState[std::size_t (n)] * stubFirState[std::size_t (n)];
        }
        return e;
    }

    /// max |(S^T S - I)_rc| of node n's current scattering matrix (6 ports + stub), computed in double.
    double junctionOrthogonalityError (int n) const noexcept
    {
        constexpr int m = kPorts + 1;
        double u[m];
        double total = 0.0;
        for (int k = 0; k < kPorts; ++k)
            total += (u[k] = adm[std::size_t (k * kNodes + n)]) * u[k];
        total += (u[kPorts] = stubAdm[std::size_t (n)]) * u[kPorts];
        double S[m][m];
        for (int r = 0; r < m; ++r)
            for (int c = 0; c < m; ++c)
                S[r][c] = 2.0 * u[r] * u[c] / total - (r == c ? 1.0 : 0.0);
        double worst = 0.0;
        for (int r = 0; r < m; ++r)
            for (int c = 0; c < m; ++c)
            {
                double v = 0.0;
                for (int k = 0; k < m; ++k)
                    v += S[k][r] * S[k][c];
                worst = std::max (worst, std::abs (v - (r == c ? 1.0 : 0.0)));
            }
        return worst;
    }

    float slotAdmittance (int slot) const noexcept { return adm[std::size_t (slot)] * adm[std::size_t (slot)]; }
    float stubAdmittance (int node) const noexcept { return stubAdm[std::size_t (node)] * stubAdm[std::size_t (node)]; }
    float nodeTotalAdmittance (int node) const noexcept { return twoOverY[std::size_t (node)] > 0.0f ? 2.0f / twoOverY[std::size_t (node)] : 0.0f; }
    float lineDecayGain (int slot) const noexcept { return lineGain[std::size_t (slot)]; }
    float lineDampCoeff (int slot) const noexcept { return lineCoeff[std::size_t (slot)]; }
    const MeshParams& params() const noexcept { return current; }

private:
    static float* align64 (float* p) noexcept
    {
        const auto addr = reinterpret_cast<std::uintptr_t> (p);
        return p + ((64 - (addr & 63)) & 63) / sizeof (float);
    }

    /// New loss coefficients. If the FIR coefficient grows, rescale its state so the storage a * s^2 never grows.
    static void setLoss (float& gain, float& coeff, float& state, float newGain, float newCoeff) noexcept
    {
        if (newCoeff > coeff && coeff >= 0.0f)
            state *= std::sqrt (coeff / newCoeff);
        gain = newGain;
        coeff = newCoeff;
    }

    /// out[i] = gain * ((1 - a) b[i+1] + a b[i]) written at w0..w0+15 of a ring with a 16-sample mirror.
    static void writeLine (float* line, int size, int w0, const float* b, float a, float gain) noexcept
    {
        const int pos = w0 & (size - 1);
        float* dst = line + pos;
        const float c0 = gain * (1.0f - a), c1 = gain * a;
        for (int i = 0; i < kBlock; ++i)
            dst[i] = c0 * b[i + 1] + c1 * b[i];
        if (pos == 0)
            std::memcpy (line + size, dst, sizeof (float) * kBlock);
    }

    std::vector<float> lineStore, stubStore;
    float* lines = nullptr;
    float* stubs = nullptr;
    int writePos = 0;

    alignas (64) std::array<float, kSlots> adm {};       ///< u = sqrt(Y) per slot
    alignas (64) std::array<float, kNodes> stubAdm {};   ///< sqrt(Y_s)
    alignas (64) std::array<float, kNodes> twoOverY {};
    alignas (64) std::array<float, kSlots> lineGain {}, lineCoeff {}, firState {};
    alignas (64) std::array<float, kNodes> stubGain {}, stubCoeff {}, stubFirState {};
    alignas (64) std::array<float, kNodes> energy {};
    std::array<float, 128> lenGain {}, lenCoeff {};

    MeshParams current {};
    bool coefficientsValid = false;
    int pendingKickNode = -1;
    float pendingKick = 0.0f;
};

} // namespace sousa::shatter
