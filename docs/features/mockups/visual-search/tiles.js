.pragma library
// Deterministic tile sets whose hues cluster around a seed, so "similar" reads visually.
function rnd(i, s) { const x = Math.sin(s * 91.7 + i * 12.9) * 43758.5453; return x - Math.floor(x); }
/// n tiles near `hue` (spread +-`spread`), lightness around `light`; every `favEvery`th is a favorite.
function near(n, hue, spread, light, seed, favEvery) {
    const out = [];
    const aspects = [0.7, 0.75, 1.0, 1.33, 0.66, 1.5, 0.8, 1.78];
    for (let i = 0; i < n; ++i) {
        const r = rnd(i, seed);
        out.push({ a: aspects[Math.floor(rnd(i + 7, seed) * aspects.length)],
                   hue: (hue + (r - 0.5) * 2 * spread + 1) % 1,
                   seed: seed * 10 + i, light: light + (rnd(i + 3, seed) - 0.5) * 0.12,
                   favorite: !!favEvery && i % favEvery === 2 });
    }
    return out;
}
