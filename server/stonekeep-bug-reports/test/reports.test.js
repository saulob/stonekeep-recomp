import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';

import { localService } from '../local/host.js';
import { readReport } from '../src/reports.js';

const FIXTURE = JSON.parse(readFileSync(new URL('./fixtures/request.json', import.meta.url), 'utf8'));
function withoutDump(overrides = {}) {
  const value = { ...FIXTURE, ...overrides };
  delete value.dump_file;
  delete value.dump_bytes;
  return value;
}

test('readReport accepts the canonical request and its envelope', () => {
  const parsed = readReport(FIXTURE);
  assert.ok(parsed.report);
  assert.equal(parsed.report.session, 'stonekeep_042');
  assert.equal(parsed.report.crash.length > 0, true);
  assert.deepEqual(parsed.dump, { file: 'stonekeep_042.dmp', bytes: 128 });
  assert.equal(parsed.clientId, FIXTURE.client_id);
});

test('readReport refuses control characters, wrong sessions and foreign fields', () => {
  assert.equal(readReport({ ...FIXTURE, crash: 'a\rb' }).code, 'bad_request');
  assert.equal(readReport({ ...FIXTURE, log_text: 'a\x01b' }).code, 'bad_request');
  assert.equal(readReport({ ...FIXTURE, session: 'stonekeep_041' }).code, 'bad_request');
  assert.equal(readReport({ ...FIXTURE, extra: 'x' }).code, 'bad_request');
  assert.equal(readReport({ ...FIXTURE, dump_bytes: 8 }).code, 'bad_request');
  assert.equal(readReport({ ...FIXTURE, dump_bytes: 9 * 1024 * 1024 }).code, 'too_large');
});

test('the service keeps reports apart by ticket, status and deletion', () => {
  const { service } = localService();
  const first = service.file(readReport(FIXTURE).report, null, 'client-a', '203.0.113.1');
  assert.equal(first.code, 'ok');
  assert.notEqual(first.ticket, '');
  const second = service.file(readReport(withoutDump({ session: 'stonekeep_043', log_file: 'stonekeep_043.log' })).report, null, 'client-b', '203.0.113.2');
  assert.equal(second.code, 'ok');
  assert.notEqual(first.ticket, second.ticket);

  const list = service.reportsList();
  assert.equal(list.reports.length, 2);
  assert.equal(list.reports[0].ticket, second.ticket);

  const claim = { ticket: first.ticket, receipt: first.receipt };
  assert.equal(service.read(claim).code, 'ok');
  assert.equal(service.read({ ticket: first.ticket, receipt: 'f'.repeat(64) }).code, 'not_found');

  service.setReportStatus(first.ticket, { status: 'investigating', fixed_version: '', player_message: '' });
  assert.equal(service.reports.status(first.ticket).status, 'investigating');
  assert.equal(service.deleteReport(first.ticket), true);
  assert.equal(service.read(claim).code, 'not_found');
  assert.equal(service.deleteReport(first.ticket), false);
});

test('a client id groups the hourly limit without storing the id', () => {
  const { service, store } = localService();
  for (let i = 0; i < 2; i++) {
    const parsed = readReport(withoutDump({ session: `stonekeep_01${i}`, log_file: `stonekeep_01${i}.log` }));
    assert.equal(service.file(parsed.report, null, parsed.clientId, '203.0.113.9').code, 'ok');
  }
  const third = readReport(withoutDump({ session: 'stonekeep_019', log_file: 'stonekeep_019.log' }));
  assert.equal(service.file(third.report, null, third.clientId, '203.0.113.9').code, 'report_hourly_limit');
  const quota = store.all('SELECT * FROM report_quota');
  assert.equal(quota.length, 2);
  assert.ok(quota.every((row) => !row.client_key.includes(FIXTURE.client_id)));
});
