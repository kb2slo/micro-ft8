---
title: Getting started with a Hermes-Lite 2 — micro-FT8
description: Set up a micro-FT8 station with a Hermes-Lite 2 and make your first FT8 QSO, from a phone browser.
pages: 1
---

<!--
  The Hermes-Lite 2's sheet: the site's page for that radio, and a one-page sheet when printed. Its
  rules are getting-started.md's header comment, the QMX's sheet, which is the one that goes in the
  box; what the two share is kept word for word, so an edit to one is made in the other.
-->

# Getting started

![Open the app](qr:http://micro-ft8.local/app.html)

micro-FT8 is a headless FT8 station for your Hermes-Lite 2 (HL2). (Have a QMX? Use [its sheet](https://micro-ft8.kalikstein.com/getting-started).) The *main board* (M5Stack Unit PoE-P4) decodes, transmits, sequences each QSO and keeps the log. The *sidekick* (AtomS3 Lite, the small cube on the short cable) runs its own WiFi network and serves the app to your phone's browser, so there is nothing to install. The queue and the sequencer are on the station, so a locked phone does not drop a QSO. Building your own? Flash both boards first: [Downloads](https://micro-ft8.kalikstein.com/downloads).

## 1. Connect it

You need the main board and sidekick on their Grove cable, your HL2 with its N2ADR filter board (tested on gateware 74.2), its power and antenna, an Ethernet cable, 5 V USB-C power for the main board, and a phone or laptop.

1. Connect the antenna, then power the HL2.
2. Run the Ethernet cable from the HL2 straight to the main board's network jack and nothing else: no switch or router.
3. Plug 5 V USB-C power (a charger, a power bank or your phone's USB-C port) into the main board's *PROG* port, beside the network jack. The sidekick starts with it. The *Host* port is not used.

## 2. Open the app

- Join the phone to the WiFi network `micro-ft8.local` and four characters (open, unless you set a password in **Settings**). Android may warn that it has no internet: stay connected.
- In the phone's browser, type [http://micro-ft8.local](http://micro-ft8.local/) in full and tap **Operate in AP mode**, or scan the code at the top.
- *It must start with `http://`, not `https://`,* which the station does not have. A browser may change it by itself (Safari may): if the page does not open, type the address again, `http://` included. If the name is not found, as on some Android phones, open [`http://192.168.4.1`](http://192.168.4.1/) instead.
- *Add the app to your Home Screen now, before you pair:* it then opens full screen with one tap, with no address to type. iPhone: in Safari, tap *Share*, then *Add to Home Screen*. Android: in Chrome, tap the three-dot menu, then *Add to Home screen*. From here on, open the app from that icon.

## 3. Pair your phone

- Open the app from its Home Screen icon. While **Operate**'s bottom bar says **Not paired**, press the button on top of the sidekick (the AtomS3 cube) once. Do not hold it: that resets its WiFi.
- A paired browser can transmit and change settings; anyone on the network can watch. It also sets the station's clock from the phone, which FT8 needs, so open the app once after every power-up, with the phone's time set automatically.

## 4. Set up your station

A new or reset station is set to `YOURCALL` in grid `CM97`, and will not transmit, not even Tune, until you set your callsign.

- Tap **Settings**, then **Station**. Enter your **Call** and your **Grid**; each saves when you leave the field. **Set from GPS →** uses the phone's location, and needs internet.
- Back in **Settings**, tap **Radio & bands** and set **Radio** to **Hermes-Lite 2**. Under **Bands**, turn on the ones you want.
- **Transmit power**, there too, starts at **Bench level**, about 2 mW: raise it, to 5 W at most, once the antenna is on.

## 5. Check that it hears

- Tap **Operate**'s bottom bar: it shows **HL2 on Ethernet** and its **Gateware** once the radio is found. *Not found:* check the cable, then switch the HL2 off and on.
- Tap a band there: the top bar fills every 15 seconds, and decodes arrive after each slot. *A busy band but no decodes:* reload the app, so it sets the clock again.
- Tap a second band to hear both at once, FT8 and FT4 on each. Each band then has its own bars, and under **Listening to** its **TX** chip sets whether the station transmits there.

## Work some stations

- *Answer a CQ:* tap a decode that ends in a blue ›, for about 30 seconds after its slot (**Undo** takes it back). The station works the exchange and logs it.
- *Call CQ:* tap **CQ FT8** on the last row of the queue, or **CQ FT4** while the band listens to FT4. It sends as many CQs as **CQs** under **Calling CQ** in **Settings**, **Station** (10 to start), every other slot, then stops. Stations that answer are worked first. On the row, tap the count to change it, or the slot to move the CQ to the other one.
- *Stop:* **Stop TX** ends the transmission on the air (**Stop CQ** also ends the CQ), and × on a queue row ends that QSO or the CQ. **Tune** sends a carrier until you tap it again.
- Close the app or lock the phone, and a QSO in progress still finishes and logs. Open it again and carry on.

## Your log

Your log is kept on the main board. On **QSOs**, newest first, each day's **Download ADI** saves that day and **Download full ADI** saves them all, for your logger or LoTW. With a **QRZ logbook key** in Settings, **Send** uploads what QRZ lacks, and **Import from QRZ** brings in the FT8 and FT4 QSOs you logged elsewhere.

## Home WiFi and updates

- *Home WiFi* (2.4 GHz only): in **Settings**, tap **Network**, then **Join a network →**, pick it and tap **Save and join**. With the phone on that network too, the same address and Home Screen icon open the app, still paired. Away from that network, the sidekick's own comes back within a minute of power-up.
- *Updates:* in **Settings**, **Software update**, then **Update** updates everything (needs internet). Flashing over USB, from the downloads page, erases the board: the sidekick starts again as a new unit.

## Questions and feedback

KB2SLO · [micro-ft8.kalikstein.com/#contact](https://micro-ft8.kalikstein.com/#contact). If something goes wrong, note the time and what you tapped, then in **Settings**, **Help & about**, tap **Email**, which fills in your versions and settings, or report it on GitHub: tap **Versions** there to copy them.
