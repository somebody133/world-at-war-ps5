# Privacy

The game has no accounts, no adverts and no analytics, and sends no reports to anybody. It talks to the network for
these things only, and for none of them unless the player turns Online play on:

| What | When | Who sees what |
|---|---|---|
| Host for friends | While a match is hosted this way | Friends connect to your console, so they see your home's IP address. They need your password. |
| Join a friend | While you play this way | Your friend's console sees your IP address. No other server is between you. |
| Your address | When you press X on the page that shows it | A public STUN server (Google's or Cloudflare's, `runtime/ps5/address.cpp`) sees your IP address and answers with it. Nothing else is sent. |
| Open router port | Only if you turn it on | Your own router is asked to open UDP port 3074, and to close it again afterwards. |
| Voice chat | Only if you turn it on | The other players in your session who have it on hear you. It is not encrypted: the friend who hosts could listen. |

Other players see the name of your PS5 user, a random number this copy made for you, and your scores.

Everything the game keeps stays in its own folder on your console: saves, `waw-settings.txt` (with the online passwords
and your friend's address, so do not share it) and `waw-log.txt`. The log leaves out player names, addresses and
passwords. Nothing is uploaded.
