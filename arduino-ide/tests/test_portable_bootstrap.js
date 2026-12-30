'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const Module = require('node:module');
const os = require('node:os');
const path = require('node:path');

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'arduino-portable-bootstrap-'));
const cliCalls = [];
const originalLoad = Module._load;
try {
  const cliDirectory = path.join(root, 'resources');
  fs.mkdirSync(cliDirectory, { recursive: true });
  const cli = path.join(cliDirectory, 'arduino-cli.exe');
  fs.writeFileSync(cli, 'test fixture');
  fs.mkdirSync(path.join(root, 'data'), { recursive: true });
  fs.writeFileSync(path.join(root, 'data', 'arduino-cli-path.txt'), 'resources/arduino-cli.exe\n');

  process.env.ARDUINO_IDE_PORTABLE_ROOT = root;
  delete process.env.ARDUINO_IDE_PORTABLE_CONFIG_READY;
  Module._load = function (request, parent, isMain) {
    if (request === 'node:child_process') {
      return {
        execFileSync: (file, args) => {
          cliCalls.push({ file, args });
          return Buffer.alloc(0);
        },
      };
    }
    return originalLoad.call(this, request, parent, isMain);
  };
  require('../portable-bootstrap.js');
  Module._load = originalLoad;

  const data = path.join(root, 'data');
  const home = path.join(data, 'home');
  const sketchbook = path.join(data, 'Sketchbook');
  const cliConfig = path.join(home, '.arduinoIDE', 'arduino-cli.yaml');
  assert.equal(os.homedir(), home);
  assert.equal(process.env.USERPROFILE, home);
  assert.equal(process.env.ARDUINO_DIRECTORIES_USER, sketchbook);
  assert.equal(process.env.ARDUINO_DIRECTORIES_DATA, path.join(data, 'Arduino15'));
  assert.equal(process.env.ARDUINO_CONFIG_FILE, cliConfig);
  assert.equal(process.env.ARDUINO_CLI_PATH, cli);
  assert.equal(process.env.ARDUINO_IDE_PORTABLE_CONFIG_READY, root);
  assert.ok(fs.statSync(path.join(sketchbook, 'libraries')).isDirectory());
  assert.ok(fs.statSync(path.join(data, 'Arduino15', 'libraries')).isDirectory());
  assert.ok(fs.readFileSync(cliConfig, 'utf8').includes('directories:'));

  assert.equal(cliCalls.length, 9);
  assert.ok(cliCalls.every((call) => call.file === cli));
  assert.ok(cliCalls.every((call) => call.args.includes('--config-file')));
  assert.ok(cliCalls.some((call) =>
    call.args[2] === 'directories.user' && call.args[3] === sketchbook
  ));
  assert.ok(cliCalls.some((call) =>
    call.args[2] === 'directories.builtin.libraries'
  ));

  const state = JSON.parse(fs.readFileSync(path.join(data, 'portable-paths.json'), 'utf8'));
  assert.equal(state.portableRoot, root);
  assert.equal(state.home, home);
  assert.equal(state.libraries, path.join(sketchbook, 'libraries'));
  assert.equal(state.cliPath, cli);
  console.log('Portable bootstrap test: OK');
} finally {
  Module._load = originalLoad;
  fs.rmSync(root, { recursive: true, force: true });
}
