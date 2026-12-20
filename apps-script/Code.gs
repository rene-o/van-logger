/**
 * Van logger -> Google Sheets receiver.
 * Setup (once):
 *  1. Create a Google Sheet. Extensions -> Apps Script. Replace Code.gs with this file. Save.
 *  2. Project Settings (gear) -> Script properties -> add TOKEN = a long random string.
 *  3. Deploy -> New deployment -> type "Web app"; Execute as: Me; Who has access: Anyone. Deploy, allow access.
 *  4. Copy the Web app URL (ends in /exec) and the TOKEN into the logger's Settings page.
 * Sheets "OBD", "Heater" and "Events" are created on first data; new columns are added as they appear.
 * Times are written as real dates and shown in the spreadsheet's time zone (File -> Settings).
 */
const SHEET_NAMES = { obd: 'OBD', heater: 'Heater', events: 'Events' };
const FIRST_COLS = ['time', 'device'];
const DROP = ['s', 't', 'b', 'up'];

function doPost(e) {
  const lock = LockService.getScriptLock();
  lock.waitLock(25000);
  try {
    const body = JSON.parse(e.postData.contents);
    const token = PropertiesService.getScriptProperties().getProperty('TOKEN');
    if (!token || body.token !== token) return reply({ ok: false, error: 'bad token' });
    const groups = {};
    for (const r of body.rows || []) {
      let t = '';
      if (r.t) t = new Date(r.t * 1000);
      else if (r.b === body.boot && body.boot_epoch) t = new Date((body.boot_epoch + r.up / 1000) * 1000);
      const row = { time: t, device: body.dev };
      for (const k of Object.keys(r)) if (!DROP.includes(k)) row[k] = r[k];
      if (row.t_last !== undefined) row.t_last = row.t_last ? new Date(row.t_last * 1000) : '';
      const name = SHEET_NAMES[r.s] || 'Other';
      (groups[name] = groups[name] || []).push(row);
    }
    const ss = SpreadsheetApp.getActiveSpreadsheet();
    let n = 0;
    for (const name of Object.keys(groups)) n += append(ss, name, groups[name]);
    return reply({ ok: true, n: n });
  } catch (err) {
    return reply({ ok: false, error: String(err) });
  } finally {
    lock.releaseLock();
  }
}

function append(ss, name, rows) {
  const sh = ss.getSheetByName(name) || ss.insertSheet(name);
  const lastCol = sh.getLastColumn();
  const header = lastCol ? sh.getRange(1, 1, 1, lastCol).getValues()[0].map(String) : [];
  let changed = false;
  const keys = FIRST_COLS.slice();
  rows.forEach(r => Object.keys(r).forEach(k => { if (!keys.includes(k)) keys.push(k); }));
  for (const k of keys) if (!header.includes(k)) { header.push(k); changed = true; }
  if (changed) {
    sh.getRange(1, 1, 1, header.length).setValues([header]).setFontWeight('bold');
    sh.setFrozenRows(1);
  }
  // hex and code strings stay text (a value like "0E10" would otherwise become a number)
  const values = rows.map(r => header.map(h => {
    const v = r[h];
    if (v === undefined || v === null) return '';
    return (typeof v === 'string' && /^[0-9A-F]/.test(v) && (h === 'hex' || h === 'msg')) ? "'" + v : v;
  }));
  sh.getRange(sh.getLastRow() + 1, 1, values.length, header.length).setValues(values);
  return values.length;
}

function reply(o) {
  return ContentService.createTextOutput(JSON.stringify(o)).setMimeType(ContentService.MimeType.JSON);
}

function doGet() {
  return reply({ ok: true, info: 'van logger endpoint; POST only' });
}
