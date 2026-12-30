// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors
const fs = require("fs");
let s = 0x12345678;
function bit() { s = (s * 1103515245 + 12345) & 0x7fffffff; return (s >> 16) & 1; }
const hin = Array.from({ length: 256 }, () => String(bit()));
const inp = Array.from({ length: 512 }, () => String(bit()));
fs.writeFileSync("input.json", JSON.stringify({ hin, inp }));
console.log("input.json written");
