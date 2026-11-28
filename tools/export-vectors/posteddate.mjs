// Records posted-date.ts behavior: token parsing, civil-day math, zoned day starts.
// Local-zone functions are recorded under several TZ values; the test sets the same TZ.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/posteddate.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const d = await lib('posted-date.ts');

const tokens = [
	'date:2024-05-01', 'date:2024-02', 'date:2023', 'date:2023-02', 'date:1900-02', 'date:2000-02',
	'date:>=2024-05-01', 'date:>2024-05-01', 'date:<=2024-05', 'date:<2024-05', 'date:>2024',
	'date:<2024', 'date:>=2024', 'date:<=2024-02-29', 'date:>2024-12-31', 'date:<2024-01-01',
	'date:2024-05..2024-07', 'date:2024-05-03..', 'date:..2024', 'date:2024-05-03..2024-05-03',
	'date:2023..2024', 'date:2024-05..2024-05-15', 'DATE:2024-05', 'Date:>=2024',
	'date:2024-13', 'date:2024-00', 'date:2024-02-30', 'date:yesterday', 'date:2024-07..2024-05',
	'date:>=2024..2025', 'date:..', 'date:', 'date:2024-', 'date:20240501', 'date:2024-5-1',
	'date:2024-05-01x', 'tag:2024', 'date:<=..2024', 'date:2024..2024-13', 'date:2024-02-30..'
];
const dayTokens = tokens.map((token) => ({ token, result: d.dateToken(token) }));

const civil = ['2024-05-01', '2024-02-29', '2023-02-29', '2024-13-01', '2024-00-10', '2024-04-31',
	'2024-5-1', '', 'abc', '0099-01-01', '1900-02-29', '2000-02-29', '9999-12-31', '2024-05-01 '];
const civilDates = civil.map((value) => ({ value, result: d.isCivilDate(value) }));

const shifts = [];
for (const day of ['2024-03-01', '2024-12-31', '2024-01-01', '2023-03-01', '2024-02-28'])
	for (const count of [-366, -30, -1, 0, 1, 7, 365])
		shifts.push({ day, count, result: d.shiftDay(day, count) });

const localDays = ['2024-05-01', '2024-03-31', '2024-10-27', '2024-03-10', '2024-11-03', '2024-12-31', '2023-01-01'];
const instants = [Date.UTC(2024, 4, 1, 0, 0, 0), Date.UTC(2024, 4, 1, 23, 59, 59), Date.UTC(2024, 2, 31, 0, 30), Date.UTC(2024, 11, 31, 23, 30), 0, Date.UTC(2024, 9, 27, 1, 0)];
const localCases = [];
for (const tz of ['UTC', 'Europe/Zurich', 'America/New_York', 'Asia/Kolkata', 'Pacific/Auckland']) {
	process.env.TZ = tz;
	for (const day of localDays)
		for (const after of [false, true])
			localCases.push({ tz, op: 'dayStartMs', day, after, result: d.dayStartMs(day, after) });
	for (const ms of instants)
		localCases.push({ tz, op: 'civilDay', ms, result: d.civilDay(new Date(ms)) });
}
process.env.TZ = 'UTC';

const zoned = [];
for (const zone of ['UTC', 'Europe/Zurich', 'America/New_York', 'Asia/Kolkata', 'Pacific/Auckland', 'Australia/Lord_Howe', 'America/Sao_Paulo'])
	for (const day of [...localDays, '2024-04-07', '2024-09-29', '2024-03-30'])
		for (const after of [false, true])
			zoned.push({ zone, day, after, result: d.zonedDayStartMs(day, zone, after) });

const zones = ['Europe/Zurich', 'UTC', 'America/New_York', 'Mars/Olympus', '', 'x'.repeat(65)].map((value) => ({
	value, result: d.validTimeZone(value) ?? null
}));

const presets = ['2024-03-10', '2024-01-05', '2024-12-31', '2023-03-01', '2024-02-29'].map((today) => ({
	today, result: d.datePresets(today)
}));

const ranges = [['', ''], ['2024-05-01', ''], ['', '2024-05-01'], ['2024-05-01', '2024-05-01'], ['2024-05-01', '2024-05-31'], ['2023-12-25', '2024-01-02'], ['2024-09-01', '']]
	.map(([from, to]) => ({ from, to, result: d.describeRange(from, to) }));
const inverted = [['', ''], ['2024-05-02', '2024-05-01'], ['2024-05-01', '2024-05-02'], ['2024-05-01', ''], ['2024-05-01', '2024-05-01']]
	.map(([from, to]) => ({ from, to, result: d.rangeInverted(from, to) }));

writeVectors('posteddate', 'panbooru/src/lib/posted-date.ts', {
	tokens: dayTokens, civilDates, shifts, localCases, zoned, zones, presets, ranges, inverted
});
