#!/usr/bin/env node
/**
 * Pack webclient/electron into app.asar (same file list as the electron-builder
 * `build.files` entry in package.json), so a portable client can be refreshed
 * without running the full electron-builder pipeline.
 *
 * Usage:
 *   node scripts/pack_app_asar.js [output.asar]
 *   default output: build/app.asar
 *
 * The runtime (NEVO.exe + dll/pak files) is not touched; copy it from a build
 * directory (e.g. NEVO/win-unpacked) and replace resources/app.asar.
 */
'use strict';

const fs = require('fs');
const os = require('os');
const path = require('path');

const ROOT = path.resolve(__dirname, '..');
const SRC = path.join(ROOT, 'webclient', 'electron');
const DEFAULT_OUT = path.join(ROOT, 'build', 'app.asar');

// Keep in sync with package.json -> build.files.
const FILES = [
  'main.js',
  'package.json',
  'preload.js',
  'updater.js',
  'apply_update.js',
  'app-icon.ico',
];
const DIRS = ['splash'];

function main() {
  const out = path.resolve(process.argv[2] || DEFAULT_OUT);
  const asarPath = path.join(SRC, 'node_modules', '@electron', 'asar');
  let asar;
  try {
    asar = require(asarPath);
  } catch (e) {
    console.error('Cannot load @electron/asar from ' + asarPath + ': ' + e.message);
    console.error('Run `npm install` in webclient/electron first.');
    process.exit(1);
  }

  const stage = fs.mkdtempSync(path.join(os.tmpdir(), 'nevo-asar-'));
  try {
    for (const file of FILES) {
      const from = path.join(SRC, file);
      if (!fs.existsSync(from)) throw new Error('missing app file: ' + from);
      fs.copyFileSync(from, path.join(stage, file));
    }
    for (const dir of DIRS) {
      const from = path.join(SRC, dir);
      if (!fs.existsSync(from)) throw new Error('missing app dir: ' + from);
      fs.cpSync(from, path.join(stage, dir), { recursive: true });
    }

    fs.mkdirSync(path.dirname(out), { recursive: true });
    asar.createPackage(stage, out)
      .then(() => {
        const size = fs.statSync(out).size;
        console.log(`packed ${out} (${size} bytes)`);
      })
      .catch((e) => {
        console.error('pack failed: ' + (e && e.stack || e));
        process.exitCode = 1;
      })
      .finally(() => {
        fs.rmSync(stage, { recursive: true, force: true });
      });
  } catch (e) {
    fs.rmSync(stage, { recursive: true, force: true });
    console.error('pack failed: ' + (e && e.stack || e));
    process.exit(1);
  }
}

main();
