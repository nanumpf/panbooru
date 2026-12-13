// ==UserScript==
// @name         Panbooru: open Gelbooru tag editor
// @namespace    panbooru
// @version      1
// @description  Opens the edit form when Panbooru's E shortcut opened this post.
// @match        https://gelbooru.com/index.php?page=post&s=view*
// @run-at       document-idle
// @grant        none
// ==/UserScript==

// Panbooru's E shortcut opens the post page with #panbooru-edit. Gelbooru has no separate edit
// URL: its "Edit" link shows the form in place, so this clicks it. Install with Tampermonkey or
// Violentmonkey: Settings > Keyboard shortcuts > Edit on booru > Copy userscript, then paste it
// into a new script. See docs/booru-edit-userscript.md.
(function () {
	'use strict';
	if (location.hash !== '#panbooru-edit')
		return;
	// Drop the marker so a reload or back navigation doesn't toggle the form again.
	history.replaceState(null, '', location.pathname + location.search);

	const editLink = Array.from(document.querySelectorAll('a'))
		.find((a) => a.textContent.trim() === 'Edit');
	if (!editLink) {
		console.warn('[panbooru] no Edit link on this page');
		return;
	}
	editLink.click();

	const tags = document.querySelector('textarea[name="tags"], #tags');
	if (tags) {
		tags.scrollIntoView({ block: 'center' });
		tags.focus();
	}
})();
