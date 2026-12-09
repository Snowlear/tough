# Runbook: signed builds without a prompt, and uploads to a Google Play testing track

Step by step, as it was done once and worked (December 2026). Written for a developer and for an agent
working for one: every step says who does it. `docs/android.md` explains the same tools more briefly.

When this is done:

- a signed bundle can be built without anyone typing the upload key's password;
- `tools/play.py` can put that bundle on a testing track of the game in Google Play.

Production is left out on purpose. A release to everyone is made by a person, in Play Console.

## What an agent must leave to the person

- Signing in to Google, and any verification code.
- Typing the upload key's password (step 1 asks for it in a terminal; the agent starts the script, the
  person types).
- Accepting terms of service (Google Cloud asks on first use).
- Approving the download of the key file, where the browser asks.
- The word "go" before every real upload. A dry run and `tracks` change nothing and need no asking.

And an agent never opens, prints or copies the contents of the key file or of the `.pass` file. It may move
the files and check that they exist.

## 1. Keep the upload key's password (Windows)

Who: the agent starts it, the person types the password.

```powershell
& C:\path\to\tough\tools\keypass.ps1 -Keystore C:\Users\you\keys\upload.jks
```

The script asks for the password without showing it, tries the keystore with it and answers
`the keystore opens with it`, then keeps it in `upload.jks.pass`, encrypted by Windows for that account.
A game's `android.ps1` calls `keypass.ps1 -Keystore ... -Use` before the build; from then on
`.\android.ps1 --aab --keystore ... --key-alias upload` signs without asking.

Check, without showing anything: after `-Use`, `keytool -list -keystore upload.jks -storepass:env TOUGH_KS_PASS`
exits with 0.

## 2. Google Cloud: the API and a service account

Who: the person signs in; the agent may do the clicking if the person asked it to.

1. Open `https://console.cloud.google.com/apis/library/androidpublisher.googleapis.com`.
   On a first visit a welcome window asks for the country and for the terms of service: the person
   answers it. A project is needed; a new account gets "My First Project" by itself. Note its id (it is in
   the address after `project=`).
2. Press **Enable**. The page then says `Status: Enabled`.
3. Open `https://console.cloud.google.com/iam-admin/serviceaccounts/create?project=PROJECT_ID`.
   Name: `play-upload` (the id fills itself in). A description helps later. No roles, no principals:
   press **Done** / **Create and close**. The list now shows
   `play-upload@PROJECT_ID.iam.gserviceaccount.com`; note that address and the number in the last column
   (the account's unique id).
4. Open `https://console.cloud.google.com/iam-admin/serviceaccounts/details/UNIQUE_ID/keys?project=PROJECT_ID`.
   **Add key**, **Create new key**, type **JSON**, **Create**. A file named `PROJECT_ID-xxxxxxxxxxxx.json`
   is downloaded (about 2 KB). In the Claude desktop app's browser the download waits until the person
   approves it; it then lands in the Downloads folder.
5. Move the file, unopened, to where the tool looks: `~/keys/play-service-account.json`
   (or anywhere, with `--key FILE` or `$TOUGH_PLAY_KEY`). Never into a repository.

## 3. Play Console: let the service account release to testing tracks

Who: an owner or admin of the developer account signs in; the agent may do the clicking if asked.

1. Open `https://play.google.com/console/u/0/developers`, choose the developer account, then
   **Users and permissions** (`.../developers/DEVELOPER_ID/users-and-permissions`), **Invite new users**
   (`.../users-and-permissions/invite`).
2. E-mail address: the service account's address from step 2. Leave "expiry date" and "account admin" off.
3. Under app permissions press **Add app**, tick the game, **Apply**. In the window of permissions that
   opens:
   - "View app information (read-only)" is ticked already; the read-only quality one is ticked and locked;
   - tick **Release apps to testing tracks**;
   - leave everything else empty, above all "Release to production" and "Admin".
   **Apply**. The app's row now says 3 permissions.
4. Leave the account-wide permissions closed. **Invite user**, then **Send invite**. The service account
   appears in the list as Active at once (it has nothing to accept).

The console was in Turkish when this was written, and these are the labels as they were seen: Kullanıcılar
ve izinler; Yeni kullanıcılar davet et; Uygulama ekle; Uygula; Uygulamaları test kanallarına yayınlama;
Kullanıcı davet et; Davetiye gönder. The English ones above are their usual wording and may differ a little.

## 4. Try it

```bash
python tools/play.py tracks --package com.you.mygame
```

lists the tracks and what is on each, for example:

```
com.you.mygame: its tracks
  production               (empty)
  beta                     (empty)
  alpha                    completed  7 (1.0.2)        builds 7
  internal                 completed  4 (1.0.0)        builds 4
```

`alpha` is the closed test here, `internal` the internal test, `beta` the open test. A closed track that was
given its own name in Play Console is listed under that name.

Then, with a bundle whose build number is not on Google Play yet:

```bash
python tools/play.py upload --package com.you.mygame --aab build/android/mygame.aab --track alpha --notes notes.txt --name "1.0.3 (8)" --dry
```

Google takes the bundle and checks the release; nothing is published. The same line without `--dry`
publishes it to the track's testers.

## 5. The store page's words, in every language

The same tool sends the store page (title, short and full description) from a text file, a language a block:

```
=== en-US
title: My Game
short: What it is, in a line.

The full description, as many lines as it takes.

=== cs-CZ
title: ...
```

```bash
python tools/play.py listings --package com.you.mygame --file listing.txt --dry    # Google checks them; nothing changes
python tools/play.py listings --package com.you.mygame --file listing.txt          # only the pages that differ are sent
```

It needs one more permission for the service account, given as in step 3 (Users and permissions, the service
account, its app, the arrow at the right of the app's row): **Manage store presence** (in Turkish: Mağazadaki
varlığı yönetme; it brings "manage policy declarations" with it). Save, and confirm.

A page in a language Google Play does not have yet is made by sending it. Language names that were taken
as written here: en-US, tr-TR, de-DE, es-ES, es-419, es-US, fr-FR, fr-CA, it-IT, nl-NL, pl-PL, pt-BR, pt-PT,
ru-RU, sv-SE, ja-JP, ko-KR, zh-CN, az-AZ, id, vi, uk, cs-CZ, da-DK, el-GR, fi-FI, hu-HU, no-NO, ro, sk, bg, hr,
ms, sr. Changed pages go through Google's review like any change to the store page; pictures are not sent
by this tool, and a language without its own uses the default language's.

## What can go wrong

| What it says | What it means |
|---|---|
| `Version code N has already been used` | That build number is on Google Play already. Make a new build. A dry run needs a new number too |
| 401, or 403 with a word about permission | The invite of step 3 is missing a permission or the wrong app was ticked. New rights can take a while to work |
| a word about `draft` | The app has never been published: add `--status draft` and send the release out in Play Console |
| `changesNotSentForReview` | Add `--hold-review` |
| `no service account key at ...` | The key file of step 2 is not where the tool looks |
| the build still asks for the password | `upload.jks.pass` was made by another Windows account or on another PC: run step 1 again |

## Undoing it

- `tools\keypass.ps1 -Keystore ... -Forget` removes the kept password.
- In Google Cloud, the service account's Keys tab: delete the key, and the downloaded file is worth nothing.
- In Play Console, Users and permissions: remove the service account.
