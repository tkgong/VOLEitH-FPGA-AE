// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The VOLE-ocity Authors

pragma circom 2.0.0;
include "circomlib/circuits/sha256/sha256compression.circom";

template Main() {
    signal input hin[256];
    signal input inp[512];
    signal output out[256];
    component c = Sha256compression();
    for (var i = 0; i < 256; i++) c.hin[i] <== hin[i];
    for (var i = 0; i < 512; i++) c.inp[i] <== inp[i];
    for (var i = 0; i < 256; i++) out[i] <== c.out[i];
}
component main = Main();
