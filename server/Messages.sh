#! /usr/bin/env bash
# SPDX-FileCopyrightText: 2024 Akseli Lahtinen <akselmo@akselmo.dev>
# SPDX-License-Identifier: CC0-1.0

$XGETTEXT `find . -name "*.cpp"` -o $podir/farside-server.pot
