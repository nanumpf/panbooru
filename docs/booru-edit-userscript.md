# Edit on booru (userscript)

**E** (Settings > Keyboard shortcuts > Edit on booru) opens the Gelbooru page of the open image or
the hovered tile with the tag editor already open. **B** opens the same page without it.

Gelbooru has no separate URL for editing a post: the **Edit** link on the post page shows the form
in place. So E opens `index.php?page=post&s=view&id=<id>#panbooru-edit`, and a userscript in your
browser sees that marker and clicks Edit. The browser keeps the `#...` part to itself; Gelbooru never
receives it.

## Install

1. Install [Tampermonkey](https://www.tampermonkey.net) or
   [Violentmonkey](https://violentmonkey.github.io) in the browser that opens Gelbooru links.
2. In Panbooru, open Settings > Keyboard shortcuts and click **Copy userscript** next to
   Edit on booru.
3. Create a new script in the extension, replace its contents with the clipboard, and save.

You need to be logged in to Gelbooru in that browser to edit.

## Without the userscript

E opens the plain post page, just like B. Panbooru can't tell whether the script is installed.

## When it stops working

If E opens the page but not the editor, Gelbooru probably changed its page. The browser console
then shows `[panbooru] no Edit link on this page`. The script looks for the first link whose text
is exactly "Edit" and then focuses the tags box (`textarea[name="tags"]` or `#tags`). Its source
is `src/app/userscripts/gelbooru-edit.user.js`; after fixing it there, copy it again from Settings.
