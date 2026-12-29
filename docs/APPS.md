# Apps: other programs on your player

Status: **new in Beta 9.3.76.** Beta 9.3.73 and older don't have it. Tried on one player so far.

Reborn, the music player, is one program on Y2Linux. You can put others beside it: a game, a reader, a tool, or a
different start screen in place of Reborn. Updates keep what you installed.

> **After Beta 9.3.79 (not released yet):** apps come from the store on the player, and each is locked in by itself. Up
> to Beta 9.3.79 there is no store, and an app can use everything on the player: install only what you trust.

## What an app can do

Before you install an app, the player shows what it may use: **sound, the internet, reading your files, vibration**, or
nothing of these. The player holds it to that. An app can never change or delete your music, see your settings and
passwords, or look into other apps.

A few programs need **full access**, mostly start screens. They are never in the store, and the player asks you first.
Those can change everything: install them only from people you trust.

## Get apps from the store

**Home > Apps > Get Apps**, with Wi-Fi on. Choose one, read what it may use, **Install**. The store's apps are built from
their source code and looked at by a person before they are in it. If one turns out to be bad it is taken back: the player
says why and doesn't open it any more.

## Add an app by hand

An app is one folder with a file named `manifest.json` in it.

1. Connect the player to your computer, or put its SD card into the computer.
2. Make a folder named **Apps** on Internal Storage or on the SD card, if there is none.
3. Copy the app's folder into it, so that you have, for example, `Apps/hello/manifest.json`.
4. On the player, open **Home > Apps**. (Not there? **Settings > Library > Home Menu** puts it back.)
5. Choose the app, then **Install**. The player copies it to its own storage; you can delete the folder in **Apps**
   afterwards.

## Use it

- **Open:** Home > Apps, choose it, **Open**. **Music stops while an app is open**, because one program runs at a time.
- **All apps at once:** hold **Back** on Reborn's Home. The wheel goes through the apps, **Select** opens one, holding
  **Select** shows what it may do and removes it, **Back** returns to Home.
- **Leave:** hold **Back** for about a second. Reborn comes back with the same page of apps, and with your queue and
  your place in the song.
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
| "needs a newer Y2Linux" | Update the player. |
| "… stopped by itself the last time" | The app crashed. Your music and settings are not affected by that alone. |

A fault in an app belongs with the person who made it. A fault in installing, opening or leaving apps belongs in
[our issues](https://github.com/SchulzCode/Y2Linux/issues).

## Make your own

[Make an app](developer/APP-GUIDE.md): from an empty folder to an app in the store. You try it in a window on your computer.
You need no change to Reborn or Y2Linux.
