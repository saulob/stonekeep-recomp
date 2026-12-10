import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';

const ROOT = new URL('../', import.meta.url);

function read(path) {
  return readFileSync(new URL(path, ROOT), 'utf8');
}

test('the service is its own Worker, Durable Object and database', () => {
  const config = read('wrangler.toml');
  assert.match(config, /name = "stonekeep-bug-report"/);
  assert.match(config, /class_name = "StonekeepReportDesk"/);
  assert.match(config, /new_sqlite_classes = \["StonekeepReportDesk"\]/);
  assert.match(config, /name = "REPORTS"/);
  const namespaces = [...config.matchAll(/namespace_id = "([^"]+)"/g)].map((match) => match[1]);
  assert.equal(namespaces.length, 1);
  assert.match(namespaces[0], /^[1-9][0-9]{2,8}$/);
  assert.notEqual(namespaces[0], '1001');
  assert.notEqual(namespaces[0], '1301');
  assert.notEqual(namespaces[0], '2701');
  assert.notEqual(namespaces[0], '4101');
  assert.notEqual(namespaces[0], '5005');
});

test('only the admin token secret is read, and no other project\'s', () => {
  const sources = ['src/admin.js', 'src/worker.js', 'src/api.js', 'src/service.js'].map(read).join('\n');
  const secrets = [...sources.matchAll(/env\.([A-Z0-9_]+)/g)].map((match) => match[1]);
  assert.deepEqual([...new Set(secrets)].filter((name) => name.endsWith('_TOKEN')), ['SK_BUG_REPORT_ADMIN_TOKEN']);
  for (const foreign of ['DCP_', 'OSL_', 'JPT_', 'SOS_']) assert.ok(!sources.includes(foreign));
});

test('the package is private and names the Stonekeep service', () => {
  const pkg = JSON.parse(read('package.json'));
  assert.equal(pkg.name, 'stonekeep-bug-report');
  assert.equal(pkg.private, true);
  assert.equal(pkg.type, 'module');
});
