// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
const snarkjs = require("snarkjs");
const fs = require("fs");

async function main() {
    const N = parseInt(process.argv[2] || "10", 10);
    const input = JSON.parse(fs.readFileSync("input.json"));
    const wc = require("./build/main_js/witness_calculator.js");
    const wasm = fs.readFileSync("build/main_js/main.wasm");
    const calc = await wc(wasm);

    const wt = [];
    let wtns;
    for (let i = 0; i < Math.max(5, N); i++) {
        const a = process.hrtime.bigint();
        wtns = await calc.calculateWTNSBin(input, 0);
        const b = process.hrtime.bigint();
        wt.push(Number(b - a) / 1e6);
    }
    fs.writeFileSync("build/witness.wtns", wtns);

    await snarkjs.groth16.prove("build/main_0000.zkey", "build/witness.wtns");
    const pt = [];
    let proof, publicSignals;
    for (let i = 0; i < N; i++) {
        const a = process.hrtime.bigint();
        ({ proof, publicSignals } = await snarkjs.groth16.prove(
            "build/main_0000.zkey", "build/witness.wtns"));
        const b = process.hrtime.bigint();
        pt.push(Number(b - a) / 1e6);
    }

    const stats = x => {
        const m = x.reduce((p, c) => p + c, 0) / x.length;
        const sd = Math.sqrt(x.reduce((p, c) => p + (c - m) * (c - m), 0) / x.length);
        return `mean ${m.toFixed(1)} ms  min ${Math.min(...x).toFixed(1)}  max ${Math.max(...x).toFixed(1)}  sd ${sd.toFixed(1)}  (n=${x.length})`;
    };
    console.log("witness_calc :", stats(wt));
    console.log("groth16_prove:", stats(pt));

    const vkey = JSON.parse(fs.readFileSync("build/vkey.json"));
    const ok = await snarkjs.groth16.verify(vkey, publicSignals, proof);
    console.log("verify:", ok ? "OK" : "FAILED");
    fs.writeFileSync("build/proof.json", JSON.stringify(proof));
    console.log("proof_bytes(json):", JSON.stringify(proof).length);
    process.exit(ok ? 0 : 1);
}
main().catch(e => { console.error(e); process.exit(1); });
