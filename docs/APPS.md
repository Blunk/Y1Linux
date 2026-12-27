# Apps: other programs on your player

Status: **new after Beta 9.3.73.** Beta 9.3.73 and older don't have it. Tried on one player so far.

Reborn, the music player, is one program on Y2Linux. You can put others beside it: a game, a reader, a tool, or a
different start screen in place of Reborn. Updates keep what you installed.

> **Install only what you trust.** An app can use everything on the player, your music and settings included. Nobody
> checks apps, and there is no store: you get them from the people who make them.

## Add an app

An app is one folder with a file named `manifest.json` in it.

1. Connect the player to your computer, or put its SD card into the computer.
2. Make a folder named **Apps** on Internal Storage or on the SD card, if there is none.
3. Copy the app's folder into it, so that you have, for example, `Apps/hello/manifest.json`.
4. On the player, open **Home > Apps**. Apps is on Home as soon as there is one.
5. Choose the app, then **Install**. The player copies it to its own storage; you can delete the folder in **Apps**
   afterwards.

## Use it

- **Open:** Home > Apps, choose it, **Open**. **Music stops while an app is open**, because one program runs at a time.
- **Leave:** hold **Back** for a second and a half. Reborn comes back with your queue and your place in the song.
- **Update:** copy the new folder over the old one in **Apps**, then choose **Update**. What the app saved stays.
- **Remove:** Home > Apps, choose it, **Remove**. What it saved is removed too.

## Start with something other than Reborn

Some programs are made to be the start screen. They have **Start with the Player** instead of Open, and the player
starts them in place of Reborn from then on, also after an update.

To get Reborn back:
- choose Reborn in that program, if it offers it, or
- hold **Back** while the player starts; then **Home > Apps > Always Start Reborn** makes it stay.

If such a program crashes three times in a row or shows nothing for 30 seconds, Reborn starts by itself.

## If something doesn't work

| What you see | What it means |
| --- | --- |
| No Apps on Home | The player found no app. Check that the folder is `Apps/<name>/manifest.json`, not one folder deeper, and that Apps isn't hidden in the Home settings. |
| A grey name with a few words beside it | That folder can't be used; the words say why. Ask the person who made the app. |
| "… stopped by itself the last time" | The app crashed. Your music and settings are not affected by that alone. |

A fault in an app belongs with the person who made it. A fault in installing, opening or leaving apps belongs in
[our issues](https://github.com/SchulzCode/Y2Linux/issues).

## Make your own

[Writing a program for Y2Linux](developer/PROGRAMS.md): a small C library, an example of one page to copy, and
everything a program is given. You need no change to Reborn or Y2Linux, and no pull request.
