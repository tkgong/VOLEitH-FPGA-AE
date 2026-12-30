#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The VOLE-ocity Authors
cd "$(dirname "$0")" && for f in merkle*.tar.xz; do echo "unpacking $f"; tar -xJf "$f"; done
