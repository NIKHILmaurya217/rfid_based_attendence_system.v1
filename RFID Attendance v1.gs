// ============================================================
// RFID Library Attendance System - Google Apps Script
// PRODUCTION VERSION v1.0
// ============================================================
// NEW IN v1.0:
//   ✅ Student Fee Sheet management
//   ✅ Fee marking API (mark/unmark per month)
//   ✅ Dashboard stats API with fee summary
//   ✅ Student list API
//   ✅ Re-entry exit fix
// ============================================================

// ============================================================
// CONFIGURATION
// ============================================================
const SPREADSHEET_ID = 'Your Spreadsheet ID';
const STUDENT_SHEET = 'Students';
const FEE_SHEET = 'Student Fees';
const TIMEZONE = 'Asia/Kolkata';
const REPORT_EMAIL = 'example@gmail.com';
const REPORT_EMAIL2 = '';
const SEND_TIME_HOUR = 23;

// Column indices (0-based)
const S = { UID: 0, ROLL: 1, NAME: 2, CLASS: 3, PHONE: 4, ENROLLED: 5, PHOTO: 6 };
const A = { ROLL: 0, NAME: 1, CLASS: 2, ENTRY: 3, EXIT: 4, DURATION: 5, STATUS: 6 };
const F = { UID: 0, ROLL: 1, NAME: 2, CLASS: 3, TOTAL_FEE: 4, MONTHS_START: 5 };

// Fee months list (add more as needed)
const FEE_MONTHS = [
  'Jan 2026', 'Feb 2026', 'Mar 2026', 'Apr 2026',
  'May 2026', 'Jun 2026', 'Jul 2026', 'Aug 2026',
  'Sep 2026', 'Oct 2026', 'Nov 2026', 'Dec 2026'
];

let _ss = null;
function getSS() { if (!_ss) _ss = SpreadsheetApp.openById(SPREADSHEET_ID); return _ss; }
function getSSS() { return SpreadsheetApp.openById(SPREADSHEET_ID); }


// ============================================================
// ENTRY POINTS
// ============================================================
function doGet(e) {
  try {
    const p = e.parameter;
    const uid = p.uid ? p.uid.toUpperCase().trim() : null;
    const mode = p.mode || null;
    const ts = p.ts || null;
    const action = p.action || null;

    // Dashboard API endpoints
    if (action === 'dashboard') return getDashboardStats();
    if (action === 'students') return getStudentList();
    if (action === 'fees') return getFeeSheet();
    if (action === 'markfee') return markFee(p);
    if (action === 'feestatus') return getFeeStatus(p.roll);
    if (action === 'search') return searchStudent(p.q || '');
    // Inside doGet, add this line with the other action checks:
    if (action === 'uploadphoto') return json(uploadStudentPhoto(p.roll, p.photo, p.mime));

    if (!uid) return txt('RFID Attendance System v1.0 running!');
    if (mode === 'enroll') return handleEnroll(uid);
    return handleScan(uid, ts);

  } catch (err) {
    return json({ status: 'error', message: err.toString() });
  }
}

function doPost(e) {
  try {
    let d = {};

    // ── Handle both JSON and form-encoded POST ──
    if (e?.postData?.type === 'application/x-www-form-urlencoded') {
      // Form submission (from hidden iframe form)
      d = e.parameter; // parameters are already parsed
    } else if (e?.postData?.contents) {
      // JSON submission
      d = JSON.parse(e.postData.contents);
    } else {
      return json({ status:'error', message:'No data' });
    }

    // ── Photo upload ──
    if (d.action === 'uploadphoto') {
      return json(uploadStudentPhoto(d.roll, d.photo, d.mime));
    }

    // ── Attendance scan / enroll ──
    const uid = d.uid ? d.uid.toString().toUpperCase().trim() : null;
    if (!uid) return json({ status:'error', message:'No UID' });
    if (d.mode === 'enroll') return handleEnroll(uid);
    return handleScan(uid, d.offline_timestamp || null);

  } catch(err) {
    return json({ status:'error', message: err.toString() });
  }
}


// ============================================================
// HANDLE ATTENDANCE SCAN
// ============================================================


function handleScan(uid, offlineTs) {
  const ss = getSS();
  const stuSheet = ss.getSheetByName(STUDENT_SHEET);
  const student = findStudent(stuSheet, uid);

  if (!student) {
    return json({ status: 'unknown', message: 'Card not registered', uid });
  }

  const daySheet = getDaySheet(ss);
  const now = offlineTs
    ? offlineTs.includes(' ') ? offlineTs.split(' ')[1] : offlineTs
    : getTime();

  const existing = findTodayRow(daySheet, student.roll);

  if (!existing) {
    // First scan of day — Entry
    daySheet.appendRow([
      student.roll, student.name, student.cls,
      now, '', '', 'Inside'
    ]);
    const r = daySheet.getLastRow();
    daySheet.getRange(r, 1, 1, 7).setBackground('#e8f5e9');

    return json({
      status: 'success', type: 'Entry',
      name: student.name, roll: student.roll,
      studentClass: student.cls, time: now
    });

  } else {
    const row = existing.row;
    const exitVal = daySheet.getRange(row, A.EXIT + 1).getValue();
    const statusVal = daySheet.getRange(row, A.STATUS + 1).getValue();

    if (exitVal === '') {
      // Normal exit
      const entryRaw = existing.entry;
      const entryStr = entryRaw instanceof Date
        ? Utilities.formatDate(entryRaw, TIMEZONE, 'HH:mm:ss')
        : entryRaw.toString();
      const dur = calcDur(entryStr, now);

      daySheet.getRange(row, A.EXIT + 1).setValue(now);
      daySheet.getRange(row, A.DURATION + 1).setValue(dur);
      daySheet.getRange(row, A.STATUS + 1).setValue('Left');
      daySheet.getRange(row, 1, 1, 7).setBackground('#e3f2fd');

      return json({
        status: 'success', type: 'Exit',
        name: student.name, roll: student.roll,
        studentClass: student.cls, time: now, duration: dur
      });

    } else if (statusVal === 'Re-entered') {
      // Exit after re-entry
      const entryRaw2 = daySheet.getRange(row, A.ENTRY + 1).getValue();
      const entryStr2 = entryRaw2 instanceof Date
        ? Utilities.formatDate(entryRaw2, TIMEZONE, 'HH:mm:ss')
        : entryRaw2.toString();
      const dur2 = calcDur(entryStr2, now);

      daySheet.getRange(row, A.EXIT + 1).setValue(now);
      daySheet.getRange(row, A.DURATION + 1).setValue(dur2);
      daySheet.getRange(row, A.STATUS + 1).setValue('Left');
      daySheet.getRange(row, 1, 1, 7).setBackground('#e3f2fd');

      return json({
        status: 'success', type: 'Exit',
        name: student.name, roll: student.roll,
        studentClass: student.cls, time: now, duration: dur2
      });

    } else {
      // Re-entry — was Left, now coming back
      daySheet.getRange(row, A.EXIT + 1).setValue('');
      daySheet.getRange(row, A.DURATION + 1).setValue('');
      daySheet.getRange(row, A.STATUS + 1).setValue('Re-entered');
      daySheet.getRange(row, 1, 1, 7).setBackground('#fff9c4');

      return json({
        status: 'success', type: 'Re-entry',
        name: student.name, roll: student.roll,
        studentClass: student.cls, time: now
      });
    }
  }
}


// ============================================================
// HANDLE ENROLLMENT
// ============================================================
function handleEnroll(uid) {
  const ss = getSS();
  const stuSheet = ss.getSheetByName(STUDENT_SHEET);
  const existing = findStudent(stuSheet, uid);

  if (existing) {
    return json({
      status: 'already_enrolled',
      message: 'Already registered: ' + existing.name,
      name: existing.name
    });
  }

  const now = Utilities.formatDate(new Date(), TIMEZONE, 'yyyy-MM-dd HH:mm:ss');
  stuSheet.appendRow([uid, '', 'NEW STUDENT - Fill details', '', '', now]);

  // ← Auto sync new student to fee sheet immediately
  syncStudentsToFeeSheet();

  return json({
    status: 'enrolled',
    message: 'UID added. Fill Name, Roll, Class, Phone in Students sheet.',
    uid
  });
}

function refreshFeeSheetStudent(roll, name, cls) {
  const ss = getSSS();
  const feeSheet = ss.getSheetByName(FEE_SHEET);
  if (!feeSheet) return;

  const feeData = feeSheet.getDataRange().getValues();
  for (let i = 1; i < feeData.length; i++) {
    if (feeData[i][F.ROLL].toString() === roll.toString()) {
      feeSheet.getRange(i + 1, F.NAME + 1).setValue(name);
      feeSheet.getRange(i + 1, F.CLASS + 1).setValue(cls);
      return;
    }
  }
}


// ============================================================
// DASHBOARD STATS API
// Called by browser: SCRIPT_URL?action=dashboard
// ============================================================
function getDashboardStats() {
  try {
    const ss = getSSS();
    const label = Utilities.formatDate(new Date(), TIMEZONE, 'dd-MMM-yyyy');
    const today = ss.getSheetByName(label);
    const stuSheet = ss.getSheetByName(STUDENT_SHEET);
    const feeSheet = ss.getSheetByName(FEE_SHEET);

    // Student count
    const stuData = stuSheet.getDataRange().getValues();
    const students = Math.max(0, stuData.length - 1);

    // Fee summary for current month
    const currentMonth = Utilities.formatDate(new Date(), TIMEZONE, 'MMM yyyy');
    let feePaid = 0, feePending = 0;
    if (feeSheet) {
      const feeData = feeSheet.getDataRange().getValues();
      const headers = feeData[0].map(h => {
        if (!h) return '';
        if (h instanceof Date) return Utilities.formatDate(h, TIMEZONE, 'MMM yyyy');
        return h.toString();
      });
      const monthCol = headers.indexOf(currentMonth);
      if (monthCol >= 0) {
        for (let i = 1; i < feeData.length; i++) {
          if (!feeData[i][F.ROLL]) continue; // skip empty rows
          const val = feeData[i][monthCol] ? feeData[i][monthCol].toString() : 'PENDING';
          if (val.startsWith('PAID')) feePaid++;
          else if (val.startsWith('PARTIAL')) feePaid++;    // partial counts as paid
          else feePending++;  // only current month pending
        }
      }
    }

    // Today's attendance stats
    let total = 0, inside = 0, left = 0, reentry = 0;
    let recent = [];

    if (today) {
      const last = today.getLastRow();
      if (last >= 3) {
        const data = today.getRange(3, 1, last - 2, 7).getValues();
        data.forEach(r => {
          if (!r[0]) return;
          total++;
          const status = r[6] ? r[6].toString() : '';
          if (status === 'Inside') inside++;
          else if (status === 'Left') left++;
          else if (status === 'Re-entered') { reentry++; inside++; }

          const fmt = val => {
            if (!val) return '';
            if (val instanceof Date) return Utilities.formatDate(val, TIMEZONE, 'HH:mm:ss');
            return val.toString();
          };

          recent.push({
            roll: r[0] ? r[0].toString() : '',
            name: r[1] ? r[1].toString() : '',
            cls: r[2] ? r[2].toString() : '',
            entry: fmt(r[3]),
            exit: fmt(r[4]),
            dur: r[5] ? r[5].toString() : '',
            status: status || 'Inside'
          });
        });
        recent = recent.reverse().slice(0, 8);
      }
    }

    return json({
      total, inside, left, reentry, students,
      feePaid, feePending,
      currentMonth, date: label, recent
    });

  } catch (err) {
    return json({ error: err.toString() });
  }
}


// ============================================================
// STUDENT LIST API
// Called by browser: SCRIPT_URL?action=students
// ============================================================
function getStudentList() {
  try {
    const ss = getSSS();
    const stuSheet = ss.getSheetByName(STUDENT_SHEET);
    const feeSheet = ss.getSheetByName(FEE_SHEET);
    const data = stuSheet.getDataRange().getValues();

    // Get current month fee status
    const currentMonth = Utilities.formatDate(new Date(), TIMEZONE, 'MMM yyyy');
    const feeStatus = {};

    if (feeSheet) {
      const feeData = feeSheet.getDataRange().getValues();
      const headers = feeData[0].map(h => {
        if (!h) return '';
        if (h instanceof Date) return Utilities.formatDate(h, TIMEZONE, 'MMM yyyy');
        return h.toString();
      });
      const monthCol = headers.indexOf(currentMonth);
      if (monthCol >= 0) {
        for (let i = 1; i < feeData.length; i++) {
          const roll = feeData[i][F.ROLL] ? feeData[i][F.ROLL].toString() : '';
          const val = feeData[i][monthCol] ? feeData[i][monthCol].toString() : 'PENDING';
          if (roll) feeStatus[roll] = val;
        }
      }
    }

    const students = [];
    for (let i = 1; i < data.length; i++) {
      if (!data[i][S.UID]) continue;
      const roll = data[i][S.ROLL] ? data[i][S.ROLL].toString() : '';
      students.push({
        uid: data[i][S.UID] ? data[i][S.UID].toString() : '',
        roll,
        name: data[i][S.NAME] ? data[i][S.NAME].toString() : '',
        cls: data[i][S.CLASS] ? data[i][S.CLASS].toString() : '',
        phone: data[i][S.PHONE] ? data[i][S.PHONE].toString() : '',
        enrolled: data[i][S.ENROLLED] ? data[i][S.ENROLLED].toString() : '',
        photo: data[i][S.PHOTO]?.toString() || '',
        feeStatus: feeStatus[roll] || 'PENDING'
      });
    }

    return json({ students, currentMonth });

  } catch (err) {
    return json({ error: err.toString() });
  }
}


// ============================================================
// FEE SHEET API
// Called by browser: SCRIPT_URL?action=fees
// ============================================================
function getFeeSheet() {
  try {
    const ss = getSSS();
    const feeSheet = ss.getSheetByName(FEE_SHEET);
    if (!feeSheet) return json({ error: 'Fee sheet not found. Run setupFeeSheet() first.' });

    const data = feeSheet.getDataRange().getValues();
    const headers = data[0];
    const months = headers.slice(F.MONTHS_START).map(m => {
      if (!m) return '';
      if (m instanceof Date) return Utilities.formatDate(m, TIMEZONE, 'MMM yyyy');
      return m.toString();
    });

    const rows = [];
    for (let i = 1; i < data.length; i++) {
      if (!data[i][F.ROLL]) continue;
      const payments = {};
      months.forEach((m, idx) => {
        payments[m] = data[i][F.MONTHS_START + idx]
          ? data[i][F.MONTHS_START + idx].toString() : 'PENDING';
      });
      rows.push({
        uid: data[i][F.UID] ? data[i][F.UID].toString() : '',
        roll: data[i][F.ROLL] ? data[i][F.ROLL].toString() : '',
        name: data[i][F.NAME] ? data[i][F.NAME].toString() : '',
        cls: data[i][F.CLASS] ? data[i][F.CLASS].toString() : '',
        totalFee: data[i][F.TOTAL_FEE] ? data[i][F.TOTAL_FEE].toString() : '',
        payments
      });
    }

    return json({ months, rows });

  } catch (err) {
    return json({ error: err.toString() });
  }
}


// ============================================================
// MARK FEE API
// Called by browser: SCRIPT_URL?action=markfee&roll=101&month=Feb 2026&status=PAID&receipt=REC001&amount=5000
// ============================================================
function markFee(p) {
  try {
    const roll = p.roll || '';
    const month = p.month || '';
    const status = p.status || 'PAID';   // PAID / PENDING / PARTIAL
    const receipt = p.receipt || '';
    const amount = p.amount || '';

    if (!roll || !month) {
      return json({ status: 'error', message: 'Roll number and month required' });
    }

    const ss = getSSS();
    const feeSheet = ss.getSheetByName(FEE_SHEET);
    if (!feeSheet) return json({ status: 'error', message: 'Fee sheet not found' });

    const data = feeSheet.getDataRange().getValues();
    const headers = data[0];
    const monthCol = headers.indexOf(month);

    if (monthCol < 0) {
      return json({ status: 'error', message: 'Month not found: ' + month });
    }

    // Find student row
    let studentRow = -1;
    for (let i = 1; i < data.length; i++) {
      if (data[i][F.ROLL] && data[i][F.ROLL].toString() === roll) {
        studentRow = i + 1; // 1-based
        break;
      }
    }

    if (studentRow < 0) {
      return json({ status: 'error', message: 'Student not found: Roll ' + roll });
    }

    // Build cell value
    let cellValue = status;
    if (status === 'PAID' && receipt) cellValue = 'PAID:' + receipt;
    if (status === 'PARTIAL' && amount) cellValue = 'PARTIAL:' + amount;

    // Update cell
    feeSheet.getRange(studentRow, monthCol + 1).setValue(cellValue);

    // Color code
    const cell = feeSheet.getRange(studentRow, monthCol + 1);
    if (status === 'PAID') cell.setBackground('#c8e6c9'); // green
    if (status === 'PARTIAL') cell.setBackground('#fff9c4'); // yellow
    if (status === 'PENDING') cell.setBackground('#ffcdd2'); // red

    return json({
      status: 'success',
      message: 'Fee updated for Roll ' + roll + ' — ' + month + ': ' + cellValue,
      roll, month, value: cellValue
    });

  } catch (err) {
    return json({ status: 'error', message: err.toString() });
  }
}


// ============================================================
// GET FEE STATUS FOR ONE STUDENT
// ============================================================
function getFeeStatus(roll) {
  try {
    if (!roll) return json({ error: 'Roll number required' });

    const ss = getSSS();
    const feeSheet = ss.getSheetByName(FEE_SHEET);
    if (!feeSheet) return json({ error: 'Fee sheet not found' });

    const data = feeSheet.getDataRange().getValues();
    const headers = data[0];
    const months = headers.slice(F.MONTHS_START).map(m => {
      if (!m) return '';
      if (m instanceof Date) return Utilities.formatDate(m, TIMEZONE, 'MMM yyyy');
      return m.toString();
    });

    for (let i = 1; i < data.length; i++) {
      if (data[i][F.ROLL] && data[i][F.ROLL].toString() === roll) {
        const payments = {};
        months.forEach((m, idx) => {
          payments[m] = data[i][F.MONTHS_START + idx]
            ? data[i][F.MONTHS_START + idx].toString() : 'PENDING';
        });
        return json({
          roll,
          name: data[i][F.NAME] ? data[i][F.NAME].toString() : '',
          totalFee: data[i][F.TOTAL_FEE] ? data[i][F.TOTAL_FEE].toString() : '',
          payments
        });
      }
    }
    return json({ error: 'Student not found' });

  } catch (err) {
    return json({ error: err.toString() });
  }
}

function searchStudent(query) {
  try {
    if (!query || query.trim() === '') return json({ results: [] });
    query = query.toString().toLowerCase().trim();

    const ss = getSSS();
    const stuSheet = ss.getSheetByName(STUDENT_SHEET);
    const feeSheet = ss.getSheetByName(FEE_SHEET);
    const label = Utilities.formatDate(new Date(), TIMEZONE, 'dd-MMM-yyyy');
    const daySheet = ss.getSheetByName(label);

    // Today's attendance map
    const todayMap = {};
    if (daySheet && daySheet.getLastRow() >= 3) {
      const dayData = daySheet.getRange(3, 1, daySheet.getLastRow() - 2, 7).getValues();
      dayData.forEach(r => {
        if (!r[0]) return;
        const fmt = v => {
          if (!v) return '';
          if (v instanceof Date) return Utilities.formatDate(v, TIMEZONE, 'HH:mm:ss');
          return v.toString();
        };
        todayMap[r[0].toString()] = {
          entry: fmt(r[3]), exit: fmt(r[4]),
          duration: r[5] ? r[5].toString() : '', status: r[6] ? r[6].toString() : ''
        };
      });
    }

    // Fee map
    const feeMap = {};
    if (feeSheet) {
      const feeData = feeSheet.getDataRange().getValues();
      const headers = feeData[0];
      const months = headers.slice(F.MONTHS_START);
      for (let i = 1; i < feeData.length; i++) {
        const roll = feeData[i][F.ROLL] ? feeData[i][F.ROLL].toString() : '';
        if (!roll) continue;
        const payments = {};
        months.forEach((m, idx) => {
          payments[m] = feeData[i][F.MONTHS_START + idx]
            ? feeData[i][F.MONTHS_START + idx].toString() : 'PENDING';
        });
        feeMap[roll] = {
          totalFee: feeData[i][F.TOTAL_FEE] ? feeData[i][F.TOTAL_FEE].toString() : '',
          payments
        };
      }
    }

    // Search
    const stuData = stuSheet.getDataRange().getValues();
    const results = [];
    const currentMonth = Utilities.formatDate(new Date(), TIMEZONE, 'MMM yyyy');

    for (let i = 1; i < stuData.length; i++) {
      const r = stuData[i];
      const uid = r[S.UID] ? r[S.UID].toString() : '';
      const roll = r[S.ROLL] ? r[S.ROLL].toString() : '';
      const name = r[S.NAME] ? r[S.NAME].toString() : '';
      const cls = r[S.CLASS] ? r[S.CLASS].toString() : '';
      const phone = r[S.PHONE] ? r[S.PHONE].toString() : '';

      if (!(name.toLowerCase().includes(query) ||
        roll.toLowerCase().includes(query) ||
        uid.toLowerCase().includes(query) ||
        cls.toLowerCase().includes(query) ||
        phone.includes(query))) continue;

      const fee = feeMap[roll] || { totalFee: '', payments: {} };
      const paidCount = Object.values(fee.payments).filter(v => v.startsWith('PAID')).length;
      const pendingCount = Object.values(fee.payments).filter(v => v === 'PENDING').length;
      const thisMonthFee = fee.payments[currentMonth] || 'PENDING';

      results.push({
        uid, roll, name, cls, phone,
        photo: r[S.PHOTO]?.toString() || '',
        enrolled: r[S.ENROLLED] ? r[S.ENROLLED].toString() : '',
        today: todayMap[roll] || null,
        fee: {
          totalFee: fee.totalFee,
          currentMonth,
          thisMonthFee,
          paidCount,
          pendingCount,
          history: fee.payments   // ← ADD THIS — modal needs full history
        }
      });
      if (results.length >= 10) break;
    }

    return json({ results });
  } catch (err) {
    return json({ results: [], error: err.toString() });
  }
}

// ============================================================
// GET / CREATE TODAY'S SHEET
// ============================================================
function getDaySheet(ss) {
  const name = Utilities.formatDate(new Date(), TIMEZONE, 'dd-MMM-yyyy');
  let sheet = ss.getSheetByName(name);
  if (!sheet) {
    sheet = ss.insertSheet(name);
    buildDayHeader(sheet, name);
  }
  return sheet;
}

function buildDayHeader(sheet, label) {
  sheet.getRange(1, 1, 1, 7).merge()
    .setValue('Library Attendance — ' + label)
    .setBackground('#1a237e').setFontColor('#fff')
    .setFontSize(13).setFontWeight('bold')
    .setHorizontalAlignment('center');
  sheet.setRowHeight(1, 36);

  const h = ['Roll No', 'Name', 'Class', 'Entry Time', 'Exit Time', 'Duration', 'Status'];
  sheet.getRange(2, 1, 1, 7).setValues([h])
    .setBackground('#283593').setFontColor('#fff')
    .setFontWeight('bold').setHorizontalAlignment('center');
  sheet.setRowHeight(2, 28);

  [90, 160, 100, 100, 100, 90, 100].forEach((w, i) => sheet.setColumnWidth(i + 1, w));
  sheet.setFrozenRows(2);
}


// ============================================================
// LOOKUP HELPERS
// ============================================================
function findStudent(sheet, uid) {
  const data = sheet.getDataRange().getValues();
  for (let i = 1; i < data.length; i++) {
    if (data[i][S.UID]?.toString().toUpperCase().trim() === uid) {
      return {
        roll: data[i][S.ROLL]?.toString() || '',
        name: data[i][S.NAME]?.toString() || '',
        cls: data[i][S.CLASS]?.toString() || '',
        photo: data[i][S.PHOTO]?.toString() || '',
      };
    }
  }
  return null;
}

function findTodayRow(sheet, roll) {
  const last = sheet.getLastRow();
  if (last < 3) return null;
  const data = sheet.getRange(3, 1, last - 2, 7).getValues();
  for (let i = 0; i < data.length; i++) {
    if (data[i][A.ROLL]?.toString().trim() === roll?.toString().trim()) {
      return {
        row: i + 3,
        entry: data[i][A.ENTRY] instanceof Date
          ? Utilities.formatDate(data[i][A.ENTRY], TIMEZONE, 'HH:mm:ss')
          : data[i][A.ENTRY].toString()
      };
    }
  }
  return null;
}


// ============================================================
// DURATION CALCULATION
// ============================================================
function calcDur(entryVal, exitStr) {
  try {
    const today = Utilities.formatDate(new Date(), TIMEZONE, 'yyyy-MM-dd');
    let entryMs, exitMs;

    entryMs = entryVal instanceof Date
      ? entryVal.getTime()
      : new Date(today + ' ' + entryVal).getTime();

    exitMs = exitStr instanceof Date
      ? exitStr.getTime()
      : new Date(today + ' ' + exitStr).getTime();

    const diff = exitMs - entryMs;
    if (isNaN(diff) || diff <= 0) return 'N/A';

    const m = Math.floor(diff / 60000);
    const h = Math.floor(m / 60);
    return h > 0 ? `${h}h ${m % 60}m` : `${m}m`;
  } catch (_) { return 'N/A'; }
}


// ============================================================
// TIME HELPER
// ============================================================
function getTime() {
  return Utilities.formatDate(new Date(), TIMEZONE, 'HH:mm:ss');
}


// ============================================================
// RESPONSE HELPERS
// ============================================================
function json(obj) {
  return ContentService
    .createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.TEXT);
}

function txt(msg) {
  return ContentService.createTextOutput(msg);
}


// ============================================================
// ONE-TIME SETUP
// ============================================================
function setupSheets() {
  const ss = getSSS();

  // Students sheet
  let s = ss.getSheetByName(STUDENT_SHEET);
  if (!s) s = ss.insertSheet(STUDENT_SHEET);
  const h = ['RFID UID', 'Roll Number', 'Name', 'Class/Course', 'Phone', 'Enrolled On'];
  s.getRange(1, 1, 1, 6).setValues([h])
    .setBackground('#1a237e').setFontColor('#fff').setFontWeight('bold');
  [130, 100, 160, 110, 120, 150].forEach((w, i) => s.setColumnWidth(i + 1, w));
  s.setFrozenRows(1);

  // Fee sheet
  setupFeeSheet();

  getDaySheet(ss);
  Logger.log('Setup complete!');
}

function setupFeeSheet() {
  const ss = getSSS();
  let fs = ss.getSheetByName(FEE_SHEET);
  if (!fs) fs = ss.insertSheet(FEE_SHEET);

  // Build header row
  const headers = ['RFID UID', 'Roll No', 'Name', 'Class', 'Total Fee (₹)', ...FEE_MONTHS];
  fs.getRange(1, 1, 1, headers.length)
    .setNumberFormat('@STRING@')  // ← force plain text — prevents date conversion
    .setValues([headers])
    .setBackground('#1b5e20').setFontColor('#fff')
    .setFontWeight('bold').setHorizontalAlignment('center');
  fs.setRowHeight(1, 30);
  fs.setFrozenRows(1);

  // Column widths
  [130, 80, 160, 100, 120].forEach((w, i) => fs.setColumnWidth(i + 1, w));
  for (let i = 0; i < FEE_MONTHS.length; i++) fs.setColumnWidth(i + 6, 100);

  // Sync students into fee sheet
  syncStudentsToFeeSheet();

  Logger.log('Fee sheet ready!');
}

function syncStudentsToFeeSheet() {
  const ss = getSSS();
  const stuSheet = ss.getSheetByName(STUDENT_SHEET);
  const feeSheet = ss.getSheetByName(FEE_SHEET);
  if (!stuSheet || !feeSheet) return;

  const stuData = stuSheet.getDataRange().getValues();
  const feeData = feeSheet.getDataRange().getValues();

  // Get existing rolls in fee sheet
  const existingRolls = new Set();
  for (let i = 1; i < feeData.length; i++) {
    if (feeData[i][F.ROLL]) existingRolls.add(feeData[i][F.ROLL].toString());
  }

  // Add missing students
  // Update existing rows with latest details + add missing students
  let added = 0;
  for (let i = 1; i < stuData.length; i++) {
    const roll = stuData[i][S.ROLL] ? stuData[i][S.ROLL].toString() : '';
    const name = stuData[i][S.NAME] ? stuData[i][S.NAME].toString() : '';
    const cls = stuData[i][S.CLASS] ? stuData[i][S.CLASS].toString() : '';

    // Update existing student details in fee sheet
    if (roll && existingRolls.has(roll)) {
      for (let j = 1; j < feeData.length; j++) {
        if (feeData[j][F.ROLL] && feeData[j][F.ROLL].toString() === roll) {
          feeSheet.getRange(j + 1, F.NAME + 1).setValue(name);
          feeSheet.getRange(j + 1, F.CLASS + 1).setValue(cls);
          break;
        }
      }
      continue;
    }

    if (!roll || roll === '') continue;
    const newRow = [
      stuData[i][S.UID] || '',
      roll,
      stuData[i][S.NAME] || '',
      stuData[i][S.CLASS] || '',
      '',  // Total fee — fill manually
      ...FEE_MONTHS.map(() => 'PENDING')
    ];
    feeSheet.appendRow(newRow);

    // Color all PENDING cells red
    const lastRow = feeSheet.getLastRow();
    feeSheet.getRange(lastRow, F.MONTHS_START + 1, 1, FEE_MONTHS.length)
      .setBackground('#ffcdd2');

    added++;
  }

  Logger.log('Synced ' + added + ' new students to fee sheet');
}


// ============================================================
// EMAIL DAILY REPORT
// ============================================================
function emailDailyReport() {
  const ss = getSSS();
  const label = Utilities.formatDate(new Date(), TIMEZONE, 'dd-MMM-yyyy');
  const sheet = ss.getSheetByName(label);
  if (!sheet) { Logger.log('No sheet: ' + label); return; }

  const last = sheet.getLastRow();
  let total = 0, inside = 0, left = 0;
  if (last >= 3) {
    sheet.getRange(3, 1, last - 2, 7).getValues().forEach(r => {
      if (!r[0]) return;
      total++;
      r[4] ? left++ : inside++;
    });
  }

  const pdf = exportPDF(ss, sheet);
  const body = `Dear Librarian,

Attached is the library attendance report for ${label}.

── SUMMARY ─────────────────────
  Total Visited : ${total}
  Left Library  : ${left}
  Still Inside  : ${inside}
────────────────────────────────

Regards,
Library RFID Attendance System v4.0`.trim();

  [REPORT_EMAIL, REPORT_EMAIL2].filter(Boolean).forEach(email => {
    GmailApp.sendEmail(email, 'Library Attendance — ' + label, body, {
      attachments: [pdf],
      name: 'Library Attendance System'
    });
    Logger.log('Sent to: ' + email);
  });
}

function exportPDF(ss, sheet) {
  const url = `https://docs.google.com/spreadsheets/d/${ss.getId()}/export`
    + `?format=pdf&size=A4&portrait=true&fitw=true`
    + `&sheetnames=false&printtitle=false&pagenumbers=false`
    + `&gridlines=true&gid=${sheet.getSheetId()}`;

  const resp = UrlFetchApp.fetch(url, {
    headers: { Authorization: 'Bearer ' + ScriptApp.getOAuthToken() }
  });
  const label = Utilities.formatDate(new Date(), TIMEZONE, 'dd-MMM-yyyy');
  return resp.getBlob().setName('Attendance_' + label + '.pdf');
}


// ============================================================
// TRIGGER SETUP — Run once
// ============================================================
function setupDailyTrigger() {
  ScriptApp.getProjectTriggers()
    .filter(t => t.getHandlerFunction() === 'emailDailyReport')
    .forEach(t => ScriptApp.deleteTrigger(t));

  ScriptApp.newTrigger('emailDailyReport')
    .timeBased().everyDays(1)
    .atHour(SEND_TIME_HOUR)
    .nearMinute(0)
    .create();

  Logger.log('Trigger set for ' + SEND_TIME_HOUR + ':00 daily');
}


// ============================================================
// UTILITIES
// ============================================================
function createTodaySheet() {
  Logger.log('Created: ' + getDaySheet(getSSS()).getName());
}

function testEmail() {
  emailDailyReport();
  Logger.log('Test email sent!');
}


function testUploadPhoto() {
  const testBase64 = 'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwADhQGAWjR9awAAAABJRU5ErkJggg==';
  const result = uploadStudentPhoto('1', testBase64, 'image/png');
  Logger.log(JSON.stringify(result));
}

function authorizeDrive() {
  // These force FULL Drive scope, not just readonly
  DriveApp.createFolder('RFID_AUTH_TEST'); // creates test folder
  const folders = DriveApp.getFoldersByName('RFID_AUTH_TEST');
  while (folders.hasNext()) folders.next().setTrashed(true); // deletes it immediately
  Logger.log('Full Drive access OK!');
}

function addPhotoColumn() {
  const ss       = getSSS();
  const stuSheet = ss.getSheetByName(STUDENT_SHEET);
  
  // Add "Photo" header in column G (index 6)
  stuSheet.getRange(1, 7).setValue('Photo')
    .setBackground('#1a237e')
    .setFontColor('#ffffff')
    .setFontWeight('bold')
    .setHorizontalAlignment('center');
  stuSheet.setColumnWidth(7, 200);
  
  Logger.log('Photo column added!');
}


function testPhotoUrl() {
  const ss = getSSS();
  const stuSheet = ss.getSheetByName(STUDENT_SHEET);
  const data = stuSheet.getDataRange().getValues();
  
  for (let i = 1; i < data.length; i++) {
    if (data[i][S.UID]) {
      Logger.log('Roll: ' + data[i][S.ROLL] + ' | Photo: ' + (data[i][S.PHOTO] || 'EMPTY'));
    }
  }
}


// ============================================================
// PHOTO UPLOAD
// Called via POST: { action:'uploadphoto', roll:'1', photo:'base64...', mime:'image/jpeg' }
// ============================================================
function uploadStudentPhoto(roll, base64Data, mimeType) {
  try {
    if (!roll || !base64Data) {
      return { status: 'error', message: 'Roll and photo data required' };
    }

    // Create/get a dedicated folder for student photos
    const folderName = 'Library RFID — Student Photos';
    let folder;
    const folders = DriveApp.getFoldersByName(folderName);
    if (folders.hasNext()) {
      folder = folders.next();
    } else {
      folder = DriveApp.createFolder(folderName);
      // Make folder publicly readable
      folder.setSharing(DriveApp.Access.ANYONE_WITH_LINK, DriveApp.Permission.VIEW);
    }

    // Delete old photo for this student if exists
    const oldFiles = folder.getFilesByName('student_' + roll);
    while (oldFiles.hasNext()) oldFiles.next().setTrashed(true);

    // Decode base64 and save file
    const blob = Utilities.newBlob(
      Utilities.base64Decode(base64Data),
      mimeType || 'image/jpeg',
      'student_' + roll
    );
    const file = folder.createFile(blob);

    // Make file publicly accessible
    file.setSharing(DriveApp.Access.ANYONE_WITH_LINK, DriveApp.Permission.VIEW);

    // ✅ NEW — thumbnail URL works perfectly in img tags
const fileId = file.getId();
const directUrl = 'https://lh3.googleusercontent.com/d/' + fileId + '=s400';

    // Write URL back to Students sheet column G (S.PHOTO = 6, so column 7)
    const ss = getSSS();
    const stuSheet = ss.getSheetByName(STUDENT_SHEET);
    const data = stuSheet.getDataRange().getValues();

    let updated = false;
    for (let i = 1; i < data.length; i++) {
      if (data[i][S.ROLL] && data[i][S.ROLL].toString() === roll.toString()) {
        stuSheet.getRange(i + 1, S.PHOTO + 1).setValue(directUrl); // col G
        updated = true;
        break;
      }
    }

    if (!updated) return { status: 'error', message: 'Student not found: Roll ' + roll };

    return { status: 'success', url: directUrl, message: 'Photo uploaded for Roll ' + roll };

  } catch (err) {
    return { status: 'error', message: err.toString() };
  }
}

