// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
const snarkjs = require("snarkjs");
const fs = require("fs");
(async () => {
    const N = parseInt(process.argv[2] || "20", 10);
    const { proof, publicSignals } = await snarkjs.groth16.prove(
        "build/main_0000.zkey", "build/witness.wtns");
    const vkey = JSON.parse(fs.readFileSync("build/vkey.json"));
    await snarkjs.groth16.verify(vkey, publicSignals, proof);
    const t = [];
    for (let i = 0; i < N; i++) {
        const a = process.hrtime.bigint();
        const ok = await snarkjs.groth16.verify(vkey, publicSignals, proof);
        const b = process.hrtime.bigint();
        if (!ok) throw new Error("verify failed");
        t.push(Number(b - a) / 1e6);
    }
    const m = t.reduce((x, y) => x + y, 0) / N;
    console.log(`groth16_verify: mean ${m.toFixed(2)} ms  min ${Math.min(...t).toFixed(2)}  max ${Math.max(...t).toFixed(2)}  (n=${N})`);
    process.exit(0);
})().catch(e => { console.error(e); process.exit(1); });
