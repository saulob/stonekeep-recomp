import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';

import { localService } from '../local/host.js';
import { handleAdmin, resetAdminLimits } from '../src/admin.js';
import { handlePublic } from '../src/api.js';
import { DUMP_FRAME } from '../src/reports.js';

const TOKEN = 'stonekeep-admin-token-1234567890';
const FIXTURE = JSON.parse(readFileSync(new URL('./fixtures/request.json', import.meta.url), 'utf8'));

function deskAdapter(service) {
  return {
    file: (report, dump, client, address) => service.file(report, dump, client, address),
    startDump: (claim) => service.startDump(claim),
    appendDumpChunk: (claim, offset, bytes) => service.appendDumpChunk(claim, offset, bytes),
    endDump: (claim) => service.endDump(claim),
    statuses: (claims) => service.statuses(claims),
    read: (claim) => service.read(claim),
    feedback: (fb) => service.feedback(fb),
    reports: () => service.reportsList(),
    report: (ticket) => service.reportForAdmin(ticket),
    reportDump: (ticket) => service.reportDump(ticket),
    setReportStatus: (ticket, change) => service.setReportStatus(ticket, change),
    deleteReport: (ticket) => service.deleteReport(ticket),
  };
}

function jsonPost(path, body, ip = '203.0.113.10') {
  return new Request(`https://reports.example${path}`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', 'CF-Connecting-IP': ip },
    body: JSON.stringify(body),
  });
}

function adminRequest(path, method = 'GET', token = TOKEN, body = undefined) {
  const headers = { 'CF-Connecting-IP': '203.0.113.20' };
  if (token) headers.Authorization = `Bearer ${token}`;
  if (body !== undefined) headers['Content-Type'] = 'application/json';
  return new Request(`https://reports.example${path}`, { method, headers, body });
}

async function fileOne(desk, overrides = {}, ip = '203.0.113.10') {
  const res = await handlePublic(jsonPost('/v1/reports', { ...FIXTURE, ...overrides }, ip), {}, desk);
  const body = await res.json();
  return { res, body };
}

function minidump(size = 128) {
  const bytes = new Uint8Array(size);
  bytes.set([0x4d, 0x44, 0x4d, 0x50]);
  return bytes;
}

test('public API files a report and serves its files to its owner', async () => {
  const { service } = localService();
  const desk = deskAdapter(service);
  const health = await handlePublic(new Request('https://reports.example/health'), {}, desk);
  assert.equal(health.status, 200);
  assert.equal((await health.json()).service, 'stonekeep-bug-report');

  const filed = await fileOne(desk);
  assert.equal(filed.res.status, 201);
  assert.match(filed.body.ticket, /^SK-[A-HJ-NP-Z2-9]{6}$/);
  assert.equal(filed.body.dump, 'expected');

  const claim = { ticket: filed.body.ticket, receipt: filed.body.receipt };
  const read = await handlePublic(jsonPost('/v1/reports/read', claim), {}, desk);
  assert.equal(read.status, 200);
  const stored = (await read.json()).report;
  assert.equal(stored.description, FIXTURE.description);
  assert.equal(stored.session, 'stonekeep_042');
  assert.equal(stored.log_text, FIXTURE.log_text);

  const status = await handlePublic(jsonPost('/v1/reports/status', { reports: [claim] }), {}, desk);
  assert.equal(status.status, 200);
  const statuses = (await status.json()).reports;
  assert.equal(statuses.length, 1);
  assert.equal(statuses[0].ticket, claim.ticket);
  assert.equal(statuses[0].status, 'new');
});

test('the payload is validated before anything is stored', async () => {
  const { service } = localService();
  const desk = deskAdapter(service);
  const bad = [
    [{ unknown_field: 'x' }, 'unknown field'],
    [{ log_file: 'other.log' }, 'foreign log name'],
    [{ session: 'stonekeep_041' }, 'session must match the log'],
    [{ exe_sha256: 'A'.repeat(64) }, 'sha256 must be lowercase hex'],
    [{ log_clipped: 'maybe' }, 'log_clipped must be yes or no'],
    [{ log_text: ' ' }, 'empty log'],
    [{ dump_file: 'stonekeep_041.dmp' }, 'dump name must match the log'],
    [{ description: 'x'.repeat(501) }, 'description over 500 characters'],
  ];
  for (const [overrides] of bad) {
    const { res, body } = await fileOne(desk, overrides, '203.0.113.11');
    assert.ok([400, 413].includes(res.status), `${Object.keys(overrides)[0]} refused, got ${res.status}`);
    assert.ok(body.error === 'bad_request' || body.error === 'too_large', `${Object.keys(overrides)[0]} error code`);
  }
  const ten = await fileOne(desk, { description: '1234567890' }, '203.0.113.12');
  assert.equal(ten.res.status, 201);
});

test('a crash dump is uploaded in frames and downloaded only when complete', async () => {
  const { service } = localService();
  const desk = deskAdapter(service);
  const filed = await fileOne(desk);
  const claim = { ticket: filed.body.ticket, receipt: filed.body.receipt };
  const dump = minidump(128);
  const begin = await handlePublic(jsonPost('/v1/reports/dump/start', claim), {}, desk);
  assert.equal((await begin.json()).stored, 0);

  for (let at = 0; at < dump.length; at += 64) {
    const data = dump.subarray(at, Math.min(dump.length, at + 64));
    const frame = new Uint8Array(DUMP_FRAME.headerBytes + data.length);
    frame.set([0x44, 0x49, 1, 1]);
    frame.set(data, DUMP_FRAME.headerBytes);
    const res = await handlePublic(new Request('https://reports.example/v1/reports/dump/chunk', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/octet-stream',
        'CF-Connecting-IP': '203.0.113.10',
        'X-SK-Ticket': claim.ticket,
        'X-SK-Receipt': claim.receipt,
        'X-SK-Dump-Offset': String(at),
      },
      body: frame,
    }), {}, desk);
    assert.equal(res.status, 200);
    assert.equal((await res.json()).stored, at + data.length);
  }
  const end = await handlePublic(jsonPost('/v1/reports/dump/end', claim), {}, desk);
  assert.equal(end.status, 200);
  assert.equal((await end.json()).complete, true);
  const stored = await desk.reportDump(claim.ticket);
  assert.deepEqual(stored.bytes, dump);
});

test('status, awaiting player test and the player answer', async () => {
  const { service } = localService();
  const desk = deskAdapter(service);
  const filed = await fileOne(desk);
  const claim = { ticket: filed.body.ticket, receipt: filed.body.receipt };
  const changed = await desk.setReportStatus(claim.ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'Try the new build' });
  assert.equal(changed.status, 'awaiting_player_test');
  const revision = changed.status_updated_at;
  const answer = await handlePublic(jsonPost('/v1/reports/feedback', {
    ...claim, revision, result: 'not_fixed', launcher_version: '0.2.0', game_build: 'GOG.com English v1.2',
  }), {}, desk);
  assert.equal(answer.status, 200);
  assert.equal((await answer.json()).test_feedback, 'not_fixed');
  const statuses = (await (await handlePublic(jsonPost('/v1/reports/status', { reports: [claim] }), {}, desk)).json()).reports;
  assert.equal(statuses[0].test_feedback, 'not_fixed');
});

test('limits are per client and answer report_hourly_limit', async () => {
  const { service } = localService();
  const desk = deskAdapter(service);
  const first = await fileOne(desk, { log_file: 'stonekeep_001.log', dump_file: 'stonekeep_001.dmp', session: 'stonekeep_001' });
  assert.equal(first.res.status, 201);
  const second = await fileOne(desk, { log_file: 'stonekeep_002.log', dump_file: 'stonekeep_002.dmp', session: 'stonekeep_002' });
  assert.equal(second.res.status, 201);
  const third = await fileOne(desk, { log_file: 'stonekeep_003.log', dump_file: 'stonekeep_003.dmp', session: 'stonekeep_003' });
  assert.equal(third.res.status, 429);
  assert.equal(third.body.error, 'report_hourly_limit');
});

test('the admin API needs the token and serves list, log, dump, status and delete', async () => {
  resetAdminLimits();
  const { service } = localService();
  const desk = deskAdapter(service);
  const filed = await fileOne(desk);
  const ticket = filed.body.ticket;

  const unset = await handleAdmin(adminRequest('/admin/api/reports'), {}, desk);
  assert.equal(unset.status, 503);
  const wrong = await handleAdmin(adminRequest('/admin/api/reports', 'GET', 'wrong-token-1234567890123456'), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal(wrong.status, 401);
  const list = await handleAdmin(adminRequest('/admin/api/reports'), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal(list.status, 200);
  const listed = await list.json();
  assert.equal(listed.reports.length, 1);
  assert.equal(listed.reports[0].ticket, ticket);
  assert.equal(listed.reports[0].preview, FIXTURE.description);

  const detail = await handleAdmin(adminRequest(`/admin/api/reports/${ticket}`), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal((await detail.json()).cpu, FIXTURE.cpu);
  const log = await handleAdmin(adminRequest(`/admin/api/reports/${ticket}/log`), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal(log.status, 200);
  assert.match(log.headers.get('Content-Disposition'), /SK-.+-stonekeep_042\.log/);
  assert.equal(await log.text(), FIXTURE.log_text);

  const dump = minidump(128);
  service.appendDumpChunk({ ticket, receipt: filed.body.receipt }, 0, frameOf(dump));
  service.reports.completeDump(ticket);
  const dumped = await handleAdmin(adminRequest(`/admin/api/reports/${ticket}/dump`), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal(dumped.status, 200);
  assert.deepEqual(new Uint8Array(await dumped.arrayBuffer()), dump);

  const changed = await handleAdmin(adminRequest(`/admin/api/reports/${ticket}/status`, 'POST', TOKEN, JSON.stringify({ status: 'fixed', fixed_version: '0.2.0' })), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal((await changed.json()).status, 'fixed');
  const removed = await handleAdmin(adminRequest(`/admin/api/reports/${ticket}`, 'DELETE'), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal(removed.status, 200);
  const gone = await handleAdmin(adminRequest(`/admin/api/reports/${ticket}`), { SK_BUG_REPORT_ADMIN_TOKEN: TOKEN }, desk);
  assert.equal(gone.status, 404);
});

function frameOf(bytes) {
  const frame = new Uint8Array(DUMP_FRAME.headerBytes + bytes.length);
  frame.set([0x44, 0x49, 1, 1]);
  frame.set(bytes, DUMP_FRAME.headerBytes);
  return frame;
}
