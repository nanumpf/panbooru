// Records playable.ts results.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/playable.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const p = await lib('playable.ts');

const types = [
	'video/mp4', 'video/mp4; codecs="avc1"', 'VIDEO/MP4', '  video/mp4  ;x=1', 'video/x-matroska',
	'video/webm', 'image/jpeg', 'image/gif', 'IMAGE/GIF', 'image/apng', 'image/webp',
	'image/webp; q=1', 'image/png', '', ';', 'video/mp4x', 'application/octet-stream'
].map((type) => ({ type, playable: p.playable(type), animated: p.isAnimatedMedia(type) }));

const paths = [
	'/a.mp4', '/a.M4V', '/a.webm', '/a.ogv', '/a.ogg', '/a.mov', '/a.mkv', '/images/anim.gif',
	'/a.APNG', '/a.webp', '/images/still.jpg', '/a.png', '', '/noext', '/dir.mp4/file', 'x.gif.txt'
].map((path) => ({ path, result: p.mediaTypeForPath(path) }));

writeVectors('playable', 'panbooru/src/lib/playable.ts', { types, paths });
