#pragma once
#include <JuceHeader.h>
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <algorithm>
#include <atomic>

class Osc2Analog
{
public:
    enum Waveform
    {
        kSine,
        kTriangle,
        kSaw,
        kShark,
        kPulse,
        kNumWaveforms
    };

    static constexpr int MAX_UNISON = 3;
    // Ritardo introdotto dall'anti-aliasing, in campioni alla frequenza passata
    // a prepare(). Il BLEP corregge anche i due campioni PRIMA di un fronte:
    // l'uscita e' ritardata di due campioni cosi' il fronte e' gia' noto.
    static constexpr int kLatencySamples = 2;
    static constexpr int kBlepBufferSize = 8;

    Osc2Analog() = default;
    ~Osc2Analog() = default;

    void prepare(double sampleRate)
    {
        currentSampleRate = sampleRate;
        driftStep = (float)(kDriftSpeed / sampleRate);
        rngState = 0x9E3779B9u * seedCounter().fetch_add(1, std::memory_order_relaxed) | 1u;

        // Passa-alto del 2° ordine per tutte le forme tranne la sine.
        const double gp = std::tan(kPi * (double)kPulseHpHz / sampleRate);
        const double kq = 1.0 / (double)kPulseHpQ;
        pulseHpK = kq;
        pulseHpA1 = 1.0 / (1.0 + gp * (gp + kq));
        pulseHpA2 = gp * pulseHpA1;
        pulseHpA3 = gp * pulseHpA2;
        overDecay = (float)std::exp(-1.0 / ((double)kPulseOverTau * sampleRate));

        // Correzione di risposta in frequenza della pulse (due filtri a campana).
        for (int k = 0; k < 2; ++k)
        {
            const double A = std::pow(10.0, (double)kPulseEq[k][2] / 40.0);
            const double w0 = 2.0 * kPi * (double)kPulseEq[k][0] / sampleRate;
            const double al = std::sin(w0) / (2.0 * (double)kPulseEq[k][1]);
            const double c = std::cos(w0);
            const double a0 = 1.0 + al / A;
            pulseEqB0[k] = (1.0 + al * A) / a0;
            pulseEqB1[k] = (-2.0 * c) / a0;
            pulseEqB2[k] = (1.0 - al * A) / a0;
            pulseEqA1[k] = (-2.0 * c) / a0;
            pulseEqA2[k] = (1.0 - al / A) / a0;
        }

        reset();
    }

    void reset()
    {
        for (int i = 0; i < MAX_UNISON; ++i)
        {
            phase[i] = (double)nextRandom();
            driftPos[i] = nextRandom();
            driftGoal[i] = nextRandom();
            pulseHpS1[i] = 0.0;
            for (int k = 0; k < 2; ++k) pulseEqZ1[i][k] = pulseEqZ2[i][k] = 0.0;
            pulseHpS2[i] = 0.0;
            overState[i] = 0.0f;
            prevPulse[i] = -1.0f;
            eqX1[i] = 0.0f;
            eqY1[i] = 0.0f;
            std::fill(std::begin(blepBuffer[i]), std::end(blepBuffer[i]), 0.0f);
            delayedSample[i][0] = delayedSample[i][1] = 0.0f;
            hasPrevious[i] = false;
        }
        blepIndex = 0;
    }

    void noteOn()
    {
        // TRIANGLE, SAW e SHARKTOOTH partono dallo stesso punto della reference.
        const double start = (waveform == 1) ? kTriStartPhase
                           : (waveform == 2) ? kSawStartPhase
                           : (waveform == 3) ? kSharkStartPhase : 0.0;
        // Va chiamata quando la voce e' ferma: ogni nota parte cosi' come la prima,
        // senza residui di quella precedente nel passa-alto e nell'anti-aliasing.
        if (retrig)
            for (int i = 0; i < MAX_UNISON; ++i)
            {
                phase[i] = start;
                hasPrevious[i] = false;   // il salto di fase non e' un fronte
                pulseHpS1[i] = 0.0;
                for (int k = 0; k < 2; ++k) pulseEqZ1[i][k] = pulseEqZ2[i][k] = 0.0;
                pulseHpS2[i] = 0.0;
                overState[i] = 0.0f;
                prevPulse[i] = -1.0f;
                eqX1[i] = 0.0f;
                eqY1[i] = 0.0f;
                std::fill(std::begin(blepBuffer[i]), std::end(blepBuffer[i]), 0.0f);
                delayedSample[i][0] = delayedSample[i][1] = 0.0f;
            }
    }

    void setRetrig(bool r) { retrig = r; }

    void setFrequency(float frequencyHz)
    {
        if (currentSampleRate > 0.0)
        {
            baseIncrement = frequencyHz / currentSampleRate;
            updateShapes(frequencyHz);
            updateUnisonIncrements();
        }
    }

    void setUnison(int numVoices, float detuneAmount)
    {
        voices = juce::jlimit(1, MAX_UNISON, numVoices);
        detune = juce::jlimit(0.0f, 1.0f, detuneAmount);
        invVoices = 1.0f / std::sqrt((float)voices);
        updateDetuneMultipliers();
        updateUnisonIncrements();
    }

    // Drift: ogni voce scivola a velocita' costante verso un punto casuale
    // dell'intervallo [0, ampiezza], poi ne sceglie un altro (misurato sulla
    // reference: solo verso l'alto, 0,5 volte l'intervallo al secondo).
    // Manopola 0..1 -> ampiezza in cent, interpolata sui punti misurati.
    void setDriftAmount(float amount)
    {
        driftAmount = juce::jlimit(0.0f, 1.0f, amount);
        static constexpr float kKnob[5] = { 0.0f, 0.1f, 0.3f, 0.7f, 1.0f };
        static constexpr float kCents[5] = { 0.0f, 0.16f, 1.27f, 2.88f, 4.13f };
        int i = 0;
        while (i < 3 && driftAmount > kKnob[i + 1]) ++i;
        const float u = (driftAmount - kKnob[i]) / (kKnob[i + 1] - kKnob[i]);
        const float cents = kCents[i] + (kCents[i + 1] - kCents[i]) * u;
        driftScale = cents * 0.000577623f;     // cent -> variazione relativa di frequenza
    }

    void setWaveform(int w) { waveform = w; }

    static void renderWaveform(float* destination, int size, int shape, float frequencyHz)
    {
        jassert(destination != nullptr && size > 0);
        if (destination == nullptr || size <= 0)
            return;

        shape = juce::jlimit(0, kNumWaveforms - 1, shape);
        Osc2Analog generator;
        generator.prepare((double)frequencyHz * size);
        generator.setUnison(1, 0.0f);
        generator.setDriftAmount(0.0f);
        generator.setWaveform(shape);
        generator.setFrequency(frequencyHz);
        generator.phase[0] = 0.0;

        constexpr int kSettleCycles = 40;
        const int captureStart = kSettleCycles * size + kLatencySamples;
        const int totalSamples = captureStart + size;
        for (int sample = 0; sample < totalSamples; ++sample)
        {
            const float value = generator.renderNextSample();
            if (sample >= captureStart)
                destination[sample - captureStart] = value;
        }
    }

    float renderNextSample()
    {
        float mix = 0.0f;
        for (int v = 0; v < voices; ++v)
        {
            double step = increment[v];
            {
                // Scivolamento verso l'obiettivo a velocita' costante.
                const float diff = driftGoal[v] - driftPos[v];
                if (std::abs(diff) <= driftStep) { driftPos[v] = driftGoal[v]; driftGoal[v] = nextRandom(); }
                else driftPos[v] += (diff > 0.0f) ? driftStep : -driftStep;
            }
            const float driftMult = 1.0f + driftPos[v] * driftScale;
            double effStep = step * (double)driftMult;
            if (!std::isfinite(effStep)) effStep = 0.0;
            effStep = juce::jlimit(-kMaxStep, kMaxStep, effStep);

            const double ph = phase[v];
            const float dtBlep = juce::jlimit(1.0e-6f, 0.49f, (float)std::abs(effStep));

            //==================================================================
            //  1) FRONTI dell'intervallo appena trascorso.
            //==================================================================
            float corr = 0.0f;
            if (hasPrevious[v])
                corr = correctEdges(v);

            corr += blepBuffer[v][blepIndex];
            blepBuffer[v][blepIndex] = 0.0f;

            //==================================================================
            //  2) CAMPIONE CORRENTE, senza correzioni.
            //==================================================================
            float naive = getWaveformValue(shapePhase(ph), waveform, dtBlep);
            if (waveform == 4)
            {
                naive = (ph < 0.5) ? 1.0f : -1.0f;

                if (kPulseOverEnabled)
                {
                    const float naiveP = naive;
                    overState[v] *= overDecay;
                    if (naiveP != prevPulse[v])
                        overState[v] += (naiveP > prevPulse[v]) ? kPulseOver : -kPulseOver;
                    naive += overState[v];
                    prevPulse[v] = naiveP;
                }
            }

            //==================================================================
            //  3) USCITA: campione di due passi fa + correzione.
            //==================================================================
            float sample = delayedSample[v][1] + corr;
            delayedSample[v][1] = delayedSample[v][0];
            delayedSample[v][0] = naive;

            if (waveform != 0)
            {
                if (kPostEqEnabled && (waveform == 2 || waveform == 4))
                    sample = moogPostEQ(sample, v, (float)(std::abs(effStep) * currentSampleRate));

                sample = outputHighpass(sample, v);
                if (waveform == 4) sample = pulseEq(sample * pulseGain, v);
            }

            //==================================================================
            //  4) AVANZAMENTO DI FASE.
            //==================================================================
            previousPhase[v] = ph;
            previousStep[v] = effStep;
            hasPrevious[v] = true;
            phase[v] = wrapPhase(ph + effStep);

            mix += sample;
        }

        blepIndex = (blepIndex + 1) % kBlepBufferSize;
        return mix * invVoices;
    }

private:
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr double kMaxStep = 0.99;   // periodi per campione, limite di sicurezza

    // SAW, adattata alla forma d'onda di riferimento.
    // Fase 0 = salto verso il basso. sawCurve: curvatura della rampa (varia con la nota).
    static constexpr double kSawStartPhase = 0.226;
    // TRIANGLE, adattato alla forma d'onda di riferimento.
    // Fase 0 = vertice basso, fase 0.5 = vertice alto.
    // triRise / triFall: curvatura di salita e discesa (polinomi).
    // triRoundBottom / Top: arrotondamento dei vertici, in frazioni di periodo.
    static constexpr double kTriStartPhase = 0.226;

    // SHARKTOOTH, adattato alla forma d'onda di riferimento.
    // Fase 0 = vertice basso, fase 0.5 = gradino verso l'alto.
    // sharkStep: altezza del gradino.
    static constexpr double kSharkStartPhase = 0.726;

    //==========================================================================
    //  FORME PER NOTA — adattate alle registrazioni della reference su
    //  A0 (27 Hz), A1 (54 Hz), A3 (216 Hz), A5 (864 Hz), A6 (1728 Hz).
    //  Fra un'ancora e l'altra i parametri sono interpolati sulla scala
    //  logaritmica della frequenza; fuori dal intervallo restano costanti.
    //  SAW:   amp, curva[4]
    //  TRI:   amp, salita[4], discesa[4], arrotondam. basso, alto
    //  SHARK: amp, gradino, salita[4], discesa[4], arrotondam. basso
    //  PULSE: correzione di livello in dB.
    //==========================================================================
    static constexpr int kShapeAnchors = 5;
    static constexpr float kAnchorHz[kShapeAnchors] = { 27.0f, 53.82f, 216.0f, 864.0f, 1728.0f };
    static constexpr float kSawTable[kShapeAnchors][5] = {
        { 1.02349f, -1.34564f, 4.92795f, -7.04288f, 3.29106f },
        { 1.07468f, -1.15918f, 4.71467f, -5.65664f, 2.26654f },
        { 1.10738f, -1.31870f, 4.62918f, -5.28067f, 2.61633f },
        { 1.09333f, -1.52164f, 4.90993f, -5.27575f, 2.48910f },
        { 1.08629f, -1.57673f, 4.97139f, -5.33486f, 2.37357f } };
    static constexpr float kTriTable[kShapeAnchors][11] = {
        { 1.08456f, -1.64259f, 6.56463f, -8.62388f, 3.67715f, 0.65779f, -2.54723f, 2.34453f, 0.13548f, 0.03610f, 0.00219f },
        { 1.07234f, -1.80488f, 5.59967f, -5.12763f, 1.64525f, 0.85517f, -2.95315f, 2.12180f, -0.32287f, 0.01880f, 0.00140f },
        { 1.11675f, -1.27866f, 3.04519f, -2.27710f, 1.06728f, 0.93616f, -2.34735f, 1.29854f, -0.50141f, 0.01099f, 0.00182f },
        { 1.12111f, -1.36486f, 4.15210f, -4.48317f, 2.39628f, 1.13002f, -2.90572f, 1.94956f, -0.90779f, 0.01393f, 0.00140f },
        { 1.10532f, -1.69796f, 5.08135f, -4.96903f, 2.08326f, 1.37926f, -3.29249f, 1.82580f, -0.61816f, 0.01786f, 0.00140f } };
    static constexpr float kSharkTable[kShapeAnchors][11] = {
        { 0.61300f, 0.28714f, -0.18280f, 1.07057f, -1.83790f, 0.98777f, 0.49733f, -2.40408f, 3.55273f, -1.66656f, 0.00128f },
        { 0.63875f, 0.27588f, -0.26535f, 1.16325f, -1.37936f, 0.63080f, 0.54652f, -2.10527f, 2.36056f, -0.99551f, 0.00150f },
        { 0.67266f, 0.26467f, -0.40263f, 1.04400f, -1.00120f, 0.41447f, 0.85906f, -2.63096f, 3.09073f, -1.52610f, 0.00239f },
        { 0.66841f, 0.26293f, -0.48599f, 1.23745f, -1.36365f, 0.66511f, 0.89609f, -2.32751f, 2.36186f, -1.10821f, 0.00150f },
        { 0.65458f, 0.27313f, -0.52281f, 1.24736f, -1.29769f, 0.73887f, 0.94327f, -2.27892f, 2.18961f, -1.01680f, 0.00150f } };
    static constexpr float kPulseGainDb[kShapeAnchors] = { -0.90f, 0.0f, 0.74f, 0.84f, 0.73f };

    // Chiamata quando cambia la frequenza di base. Ricalcola le curve solo se
    // la frequenza e' cambiata di piu' dello 0,3 %.
    void updateShapes(float hz)
    {
        if (!(hz > 0.0f)) return;
        if (std::abs(hz - lastShapeHz) < 0.003f * lastShapeHz) return;
        lastShapeHz = hz;
        float x = std::log2(hz);
        const float x0 = std::log2(kAnchorHz[0]);
        const float xN = std::log2(kAnchorHz[kShapeAnchors - 1]);
        x = juce::jlimit(x0, xN, x);
        int i = 0;
        while (i < kShapeAnchors - 2 && x > std::log2(kAnchorHz[i + 1])) ++i;
        const float xa = std::log2(kAnchorHz[i]), xb = std::log2(kAnchorHz[i + 1]);
        const float u = juce::jlimit(0.0f, 1.0f, (x - xa) / (xb - xa));
        const auto mix = [&](const float* a, const float* b, int k) { return a[k] + (b[k] - a[k]) * u; };

        sawAmp = mix(kSawTable[i], kSawTable[i + 1], 0);
        for (int k = 0; k < 4; ++k) sawCurve[k] = mix(kSawTable[i], kSawTable[i + 1], 1 + k);

        triAmp = mix(kTriTable[i], kTriTable[i + 1], 0);
        for (int k = 0; k < 4; ++k) { triRise[k] = mix(kTriTable[i], kTriTable[i + 1], 1 + k);
                                      triFall[k] = mix(kTriTable[i], kTriTable[i + 1], 5 + k); }
        triRoundBottom = mix(kTriTable[i], kTriTable[i + 1], 9);
        triRoundTop = mix(kTriTable[i], kTriTable[i + 1], 10);

        sharkAmp = mix(kSharkTable[i], kSharkTable[i + 1], 0);
        sharkStep = mix(kSharkTable[i], kSharkTable[i + 1], 1);
        for (int k = 0; k < 4; ++k) { sharkRise[k] = mix(kSharkTable[i], kSharkTable[i + 1], 2 + k);
                                      sharkFall[k] = mix(kSharkTable[i], kSharkTable[i + 1], 6 + k); }
        sharkRoundBottom = mix(kSharkTable[i], kSharkTable[i + 1], 10);

        const float db = kPulseGainDb[i] + (kPulseGainDb[i + 1] - kPulseGainDb[i]) * u;
        pulseGain = std::pow(10.0f, db / 20.0f);
    }

    // Parametri correnti (inizialmente quelli di A1).
    float lastShapeHz = 0.0f;
    float pulseGain = 1.0f;
    float sawAmp = 1.07468f;
    float sawCurve[4] = { -1.15918f, 4.71467f, -5.65664f, 2.26654f };
    float triAmp = 1.07234f;
    float triRise[4] = { -1.80488f, 5.59967f, -5.12763f, 1.64525f };
    float triFall[4] = { 0.85517f, -2.95315f, 2.12180f, -0.32287f };
    float triRoundBottom = 0.0188f, triRoundTop = 0.0014f;
    float sharkAmp = 0.63875f, sharkStep = 0.27588f;
    float sharkRise[4] = { -0.26535f, 1.16325f, -1.37936f, 0.63080f };
    float sharkFall[4] = { 0.54652f, -2.10527f, 2.36056f, -0.99551f };
    float sharkRoundBottom = 0.0015f;

    static constexpr bool  kPulseOverEnabled = false;
    static constexpr float kPulseOver = 0.025f;
    static constexpr float kPulseOverTau = 180.0e-6f;

    // Passa-alto di PULSE, TRIANGLE, SAW e SHARKTOOTH, adattato alla reference.
    // Frequenza piu' alta = discesa piu' ripida (e meno bassi).
    static constexpr float kPulseHpHz = 16.6f;
    static constexpr float kPulseHpQ = 0.714f;

    static constexpr bool  kPostEqEnabled = false;
    static constexpr float kEqFmax = 8300.0f;

    static double wrapPhase(double x) { return x - std::floor(x); }

    // Fase in float per le curve, senza che l'arrotondamento la porti
    // oltre un fronte (0.5 oppure 1.0).
    static inline float shapePhase(double p) noexcept
    {
        float t = (float)p;
        if (t >= 1.0f) t = 0.99999994f;
        else if (p < 0.5 && t >= 0.5f) t = 0.49999997f;
        return t;
    }

    //==========================================================================
    //  SAW — rampa curva con salto a fine periodo.
    //  Il salto e' "secco": l'anti-aliasing lo fa il BLEP. Il cambio di
    //  pendenza nello stesso punto e' ammorbidito su un campione (dt).
    //==========================================================================
    inline float sawShape(float t, float dt) const noexcept
    {
        const float* a = sawCurve;
        float y = (2.0f * t - 1.0f)
                + t * (1.0f - t) * (a[0] + t * (a[1] + t * (a[2] + t * a[3])));

        // Salto di pendenza nel punto del reset.
        const float jump = 2.0f * a[0] + a[1] + a[2] + a[3];
        const float k = juce::jmin(dt, 0.2f);
        const float d = juce::jmin(t, 1.0f - t);
        if (d < k) y += jump * (k - d) * (k - d) / (4.0f * k);

        // Valor medio della curva, tolto per non avere offset in uscita.
        const float dc = a[0] / 6.0f + a[1] / 12.0f + a[2] / 20.0f + a[3] / 30.0f
                       + jump * k * k / 6.0f;

        return sawAmp * (y - dc);
    }

    //==========================================================================
    //  TRIANGLE — salita e discesa curve, vertici arrotondati.
    //  L'arrotondamento non scende mai sotto un campione (dt), cosi' i vertici
    //  restano puliti anche sulle note alte.
    //==========================================================================
    inline float triangleShape(float t, float dt) const noexcept
    {
        const float* a = triRise;
        const float* b = triFall;
        const bool rising = (t < 0.5f);
        const float u = rising ? 2.0f * t : 2.0f * t - 1.0f;
        const float* c = rising ? a : b;

        const float line = rising ? (2.0f * u - 1.0f) : (1.0f - 2.0f * u);
        float y = line + u * (1.0f - u) * (c[0] + u * (c[1] + u * (c[2] + u * c[3])));

        // Salto di pendenza ai due vertici.
        const float sumA = a[0] + a[1] + a[2] + a[3];
        const float sumB = b[0] + b[1] + b[2] + b[3];
        const float jumpBottom = 2.0f * (4.0f + a[0] + sumB);
        const float jumpTop = 2.0f * (-4.0f + b[0] + sumA);

        const float kb = juce::jmin(juce::jmax(triRoundBottom, dt), 0.2f);
        const float kt = juce::jmin(juce::jmax(triRoundTop, dt), 0.2f);

        const float db = std::abs(rising ? t : t - 1.0f);
        if (db < kb) y += jumpBottom * (kb - db) * (kb - db) / (4.0f * kb);

        const float dtop = std::abs(t - 0.5f);
        if (dtop < kt) y += jumpTop * (kt - dtop) * (kt - dtop) / (4.0f * kt);

        // Valor medio della curva, tolto per non avere offset in uscita.
        const float dc = 0.5f * ((a[0] + b[0]) / 6.0f + (a[1] + b[1]) / 12.0f
                               + (a[2] + b[2]) / 20.0f + (a[3] + b[3]) / 30.0f)
                       + (jumpBottom * kb * kb + jumpTop * kt * kt) / 6.0f;

        return triAmp * (y - dc);
    }

    //==========================================================================
    //  SHARKTOOTH — salita e discesa curve, gradino a meta' periodo.
    //  Il gradino e' "secco": l'anti-aliasing lo fa il BLEP. Il cambio di
    //  pendenza nello stesso punto e' ammorbidito su un campione (dt).
    //==========================================================================
    inline float sharkShape(float t, float dt) const noexcept
    {
        const float* a = sharkRise;
        const float* b = sharkFall;
        const bool rising = (t < 0.5f);
        const float u = rising ? 2.0f * t : 2.0f * t - 1.0f;
        const float* c = rising ? a : b;

        const float line = rising ? sharkAmp * (2.0f * u - 1.0f)
                                  : sharkAmp * (1.0f - 2.0f * u) + sharkStep * (1.0f - u);
        float y = line + u * (1.0f - u) * (c[0] + u * (c[1] + u * (c[2] + u * c[3])));

        // Salto di pendenza al vertice basso.
        const float sumB = b[0] + b[1] + b[2] + b[3];
        const float jumpBottom = 2.0f * (4.0f * sharkAmp + sharkStep + a[0] + sumB);

        const float kb = juce::jmin(juce::jmax(sharkRoundBottom, dt), 0.2f);
        const float db = std::abs(rising ? t : t - 1.0f);
        if (db < kb) y += jumpBottom * (kb - db) * (kb - db) / (4.0f * kb);

        // Salto di pendenza nel punto del gradino.
        const float sumA = a[0] + a[1] + a[2] + a[3];
        const float jumpTop = 2.0f * (b[0] + sumA - 4.0f * sharkAmp - sharkStep);
        const float kt = juce::jmin(dt, 0.2f);
        const float dtop = std::abs(t - 0.5f);
        if (dtop < kt) y += jumpTop * (kt - dtop) * (kt - dtop) / (4.0f * kt);

        // Valor medio della curva, tolto per non avere offset in uscita.
        const float dc = 0.5f * (0.5f * sharkStep
                               + (a[0] + b[0]) / 6.0f + (a[1] + b[1]) / 12.0f
                               + (a[2] + b[2]) / 20.0f + (a[3] + b[3]) / 30.0f)
                       + (jumpBottom * kb * kb + jumpTop * kt * kt) / 6.0f;

        return y - dc;
    }

    //==========================================================================
    //  FRONTI — trova i salti avvenuti tra il campione precedente e quello
    //  corrente e applica a ciascuno il BLEP. Ritorna la parte che va sul
    //  campione in uscita adesso.
    //  tau = posizione nell'intervallo, 0 = campione precedente, 1 = corrente.
    //==========================================================================
    float correctEdges(int v)
    {
        const double p0 = previousPhase[v];
        const double s = previousStep[v];
        return correctSegment(v, p0, p0 + s, 0.0, 1.0);
    }

    // Tratto con fase lineare da pA a pB, tra le posizioni tauA e tauB.
    float correctSegment(int v, double pA, double pB, double tauA, double tauB)
    {
        float corr = 0.0f;
        const auto tauAt = [=](double p) { return tauA + (tauB - tauA) * (p - pA) / (pB - pA); };

        if (waveform == 2 || waveform == 3)
        {
            // saw: salto in giu' a fase 0.  shark: salto in su' a fase 0.5.
            // All'indietro il segno del salto si inverte.
            const double offset = (waveform == 3) ? 0.5 : 0.0;
            const float jump = (waveform == 3) ? sharkStep : -2.0f * sawAmp;
            const int first = (int)std::floor(pA - offset);
            const int last = (int)std::floor(pB - offset);

            for (int c = first; c < last; ++c)            // in avanti
                corr += addB4(v, (float)tauAt((double)(c + 1) + offset), jump);
            for (int c = first; c > last; --c)            // all'indietro
                corr += addB4(v, (float)tauAt((double)c + offset), -jump);
        }
        else if (waveform == 4)
        {
            const float jump = 2.0f + (kPulseOverEnabled ? kPulseOver : 0.0f);
            int cycle = (int)std::floor(pA);
            const int last = (int)std::floor(pB);
            const int dir = (last >= cycle) ? 1 : -1;

            double p = pA, tau = tauA;
            for (;;)
            {
                const bool wraps = (cycle != last);
                const double edge = (double)(dir > 0 ? cycle + 1 : cycle);
                const double pEnd = wraps ? edge : pB;
                const double tauEnd = wraps ? tauAt(edge) : tauB;

                const double g0 = (p - cycle) - 0.5;
                const double g1 = (pEnd - cycle) - 0.5;
                if ((g0 < 0.0) != (g1 < 0.0))
                {
                    const double at = tau + (tauEnd - tau) * g0 / (g0 - g1);
                    corr += addB4(v, (float)at, (g1 < 0.0) ? jump : -jump);
                }
                if (!wraps) break;

                // Fronte al cambio di periodo.
                corr += addB4(v, (float)tauEnd, (dir > 0) ? jump : -jump);
                cycle += dir;
                p = edge;
                tau = tauEnd;
            }
        }
        return corr;
    }

    //==========================================================================
    //  B-SPLINE 4° ORDINE — Pekonen 2011, Tabella 2.
    //
    //  I coefficienti tabulati sono gia' scalati per un salto di -2 (reset saw).
    //  Per un salto J qualsiasi si scala di -J/2.
    //
    //  frac = posizione del salto tra il campione precedente e quello corrente.
    //  d = ritardo frazionario dalla discontinuita' al campione che la segue.
    //
    //  I quattro tap cadono sui due campioni prima e sui due dopo il salto. Il
    //  primo (b0) viene RITORNATO per l'uscita di adesso (ritardata di due
    //  campioni); gli altri tre vanno nel bus.
    //
    //  Verifiche fatte sui polinomi:
    //    d=0   -> [0, -1/12, 1, 1/12]      somma +1
    //    d=0.5 -> [-.0052, -.4010, +.4010, +.0052]  antisimmetrici, somma 0
    //    d=1   -> [-1/12, -1, 1/12, 0]     somma -1
    //    somma(d) = 1-2d  (verificato anche a d=0.25)
    //==========================================================================
    float addB4(int v, float frac, float jump)
    {
        const float d = 1.0f - juce::jlimit(0.0f, 1.0f, frac);
        const float d2 = d * d;
        const float d3 = d2 * d;
        const float d4 = d2 * d2;
        const float s = -0.5f * jump;

        const float b0 = -d4 * (1.0f / 12.0f);
        const float b1 = d4 * 0.25f - d3 * (1.0f / 3.0f) - d2 * 0.5f
            - d * (1.0f / 3.0f) - (1.0f / 12.0f);
        const float b2 = -d4 * 0.25f + d3 * (2.0f / 3.0f)
            - d * (4.0f / 3.0f) + 1.0f;
        const float b3 = d4 * (1.0f / 12.0f) - d3 * (1.0f / 3.0f) + d2 * 0.5f
            - d * (1.0f / 3.0f) + (1.0f / 12.0f);

        blepBuffer[v][(blepIndex + 1) % kBlepBufferSize] += s * b1;
        blepBuffer[v][(blepIndex + 2) % kBlepBufferSize] += s * b2;
        blepBuffer[v][(blepIndex + 3) % kBlepBufferSize] += s * b3;
        return s * b0;
    }

    inline float outputHighpass(float x, int v) noexcept
    {
        const double v3 = (double)x - pulseHpS2[v];
        const double v1 = pulseHpA1 * pulseHpS1[v] + pulseHpA2 * v3;
        const double v2 = pulseHpS2[v] + pulseHpA2 * pulseHpS1[v] + pulseHpA3 * v3;
        pulseHpS1[v] = 2.0 * v1 - pulseHpS1[v];
        pulseHpS2[v] = 2.0 * v2 - pulseHpS2[v];
        return (float)((double)x - pulseHpK * v1 - v2);
    }

    // Due filtri a campana (forma diretta trasposta) in cascata.
    inline float pulseEq(float x, int v) noexcept
    {
        double y = (double)x;
        for (int k = 0; k < 2; ++k)
        {
            const double out = pulseEqB0[k] * y + pulseEqZ1[v][k];
            pulseEqZ1[v][k] = pulseEqB1[k] * y - pulseEqA1[k] * out + pulseEqZ2[v][k];
            pulseEqZ2[v][k] = pulseEqB2[k] * y - pulseEqA2[k] * out;
            y = out;
        }
        return (float)y;
    }

    inline float moogPostEQ(float x, int v, float f0) noexcept
    {
        const float f = juce::jmin(f0, kEqFmax);
        const float f2 = f * f;
        const float g = 0.5400f + 4.473e-5f * f;
        const float b = 0.3894f - 3.102e-4f * f + 2.417e-8f * f2;
        const float a = juce::jlimit(-0.95f, 0.95f,
            0.6398f - 2.417e-4f * f + 1.335e-8f * f2);
        const float y = g * (x - b * eqX1[v]) + a * eqY1[v];
        eqX1[v] = x;
        eqY1[v] = y;
        return y;
    }

    // Curva senza anti-aliasing (il pulse e' gestito a parte).
    float getWaveformValue(float t, int wf, float dt) const
    {
        switch (wf)
        {
        case 0:
            return std::sin(t * juce::MathConstants<float>::twoPi);
        case 1:
            return triangleShape(t, dt);
        case 2:
            return sawShape(t, dt);
        case 3:
            return sharkShape(t, dt);
        default:
            return 0.0f;
        }
    }

    void updateDetuneMultipliers()
    {
        const float spreadCents = detune * 15.0f;
        for (int v = 0; v < MAX_UNISON; ++v)
        {
            float offset = 0.0f;
            if (voices > 1)
            {
                float pos = (float)v / (float)(voices - 1);
                offset = (pos - 0.5f) * 2.0f;
            }
            detuneMult[v] = std::exp2((offset * spreadCents) / 1200.0f);
        }
    }

    void updateUnisonIncrements()
    {
        if (baseIncrement <= 0.0) return;
        for (int v = 0; v < MAX_UNISON; ++v)
            increment[v] = baseIncrement * detuneMult[v];
    }

    float nextRandom() noexcept
    {
        rngState ^= (rngState << 13);
        rngState ^= (rngState >> 17);
        rngState ^= (rngState << 5);
        return (float)(rngState >> 8) * (1.0f / 16777216.0f);
    }

    static std::atomic<uint32_t>& seedCounter() noexcept
    {
        static std::atomic<uint32_t> counter{ 1 };
        return counter;
    }

    //==========================================================================
    //  Stato
    //==========================================================================
    double currentSampleRate = 44100.0;
    double phase[MAX_UNISON] = { 0.0, 0.0, 0.0 };
    double baseIncrement = 0.0;
    double increment[MAX_UNISON] = { 0.0, 0.0, 0.0 };
    static constexpr double kDriftSpeed = 0.5;   // intervallo al secondo
    float driftPos[MAX_UNISON] = { 0.5f, 0.5f, 0.5f };
    float driftGoal[MAX_UNISON] = { 0.5f, 0.5f, 0.5f };
    float driftStep = 0.0f;
    float driftScale = 0.0f;
    float driftAmount = 0.0f;
    int voices = 1;
    float detune = 0.0f;
    float detuneMult[MAX_UNISON] = { 1.0f, 1.0f, 1.0f };
    float invVoices = 1.0f;
    int waveform = 2;
    bool retrig = true;
    uint32_t rngState = 0x12345678u;

    float blepBuffer[MAX_UNISON][kBlepBufferSize] = {};
    int blepIndex = 0;

    // Uscita ritardata e dati del campione precedente.
    float delayedSample[MAX_UNISON][kLatencySamples] = {};
    double previousPhase[MAX_UNISON] = { 0.0, 0.0, 0.0 };
    double previousStep[MAX_UNISON] = { 0.0, 0.0, 0.0 };
    bool hasPrevious[MAX_UNISON] = { false, false, false };

    double pulseHpS1[MAX_UNISON] = { 0.0, 0.0, 0.0 };
    double pulseHpS2[MAX_UNISON] = { 0.0, 0.0, 0.0 };
    // Risposta in frequenza della pulse, adattata alla reference:
    // { frequenza Hz, Q, guadagno dB } per ciascuna campana.
    static constexpr double kPulseEq[2][3] = { { 10701.7, 0.305, -0.671 }, { 20000.0, 2.369, 3.128 } };
    double pulseEqB0[2] = { 1.0, 1.0 }, pulseEqB1[2] = { 0.0, 0.0 }, pulseEqB2[2] = { 0.0, 0.0 };
    double pulseEqA1[2] = { 0.0, 0.0 }, pulseEqA2[2] = { 0.0, 0.0 };
    double pulseEqZ1[MAX_UNISON][2] = {}, pulseEqZ2[MAX_UNISON][2] = {};
    double pulseHpK = 1.4, pulseHpA1 = 1.0, pulseHpA2 = 0.0, pulseHpA3 = 0.0;
    float overState[MAX_UNISON] = { 0.0f, 0.0f, 0.0f };
    float prevPulse[MAX_UNISON] = { -1.0f, -1.0f, -1.0f };
    float eqX1[MAX_UNISON] = { 0.0f, 0.0f, 0.0f };
    float eqY1[MAX_UNISON] = { 0.0f, 0.0f, 0.0f };

    float overDecay = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Osc2Analog)
};