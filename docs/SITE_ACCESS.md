# Private installer access

This gate restricts the hosted website and its downloads. It does not license,
bind, activate, or limit ESP devices. Existing devices run without the website.

The [public local package](WEB_INSTALLER.md) is self-contained. It does not
connect to this service to check access. This guide covers only the optional
hosted instance. Export its files using the [packaging instructions](../installer/README.md).

## Owner terminal

The locally installed `lamabuddy-key` command uses the owner's existing verified
SSH connection. It generates a random 192-bit access code on the local computer;
only its SHA-256 digest is sent to the server. There is no public admin endpoint.
An internet/SSH connection is needed to issue, list, or revoke codes.

```sh
lamabuddy-key                         # Issue a code valid for 7 days from issuance
lamabuddy-key --label "Friend"         # Optional label, same 7-day default
lamabuddy-key --days 14 --label "Test" # Explicit alternate expiry
lamabuddy-key list                    # IDs, labels, expiry and status; never codes
lamabuddy-key revoke CODE_ID          # Also invalidates existing sessions
```

For another owner machine, install the repository and configure a local wrapper
that runs `tools/site-access.py --server user@your-server "$@"`. Keep host-key
verification enabled and use SSH keys. Do not put passwords in the wrapper.
The website service must be named `lamabuddy-installer`, with the admin script at
`/app/server.py` and its writable database at `/data/access.sqlite3`.

The command prints the code once. Copy it and share privately; a lost code must
be replaced. Codes are bearer credentials, reusable until expiry or revocation,
with no device count or computer binding.

## Hosting

Run `installer/access/server.py serve --origin https://your-host` behind the
existing HTTPS proxy. The proxy strips `/lamabuddy` before forwarding to port
8080 and supplies a trusted `X-Forwarded-For`. Do not publish that internal port.
Mount the exact installer release at `/srv/current` read-only, the two application
files (`server.py`, `login.html`) at `/app` read-only, and a private writable
SQLite directory at `/data`. Run as a dedicated non-root user with a read-only
container filesystem. The service is standard-library Python, with no pip
packages or signing keys to distribute.

The login screen is public. Every installer page, module, manifest, firmware
image and source archive requires a valid session. Session tokens are also
hashed in SQLite, expire after at most 8 hours, and never outlive their access
code. Cookies use Secure, HttpOnly and SameSite=Strict. POSTs require the exact
configured Origin. Both pages set a same-origin referrer policy so Chrome sends
an Origin on form submissions, while cross-origin links receive no referrer.
Login attempts are bounded per client and globally; neither code nor cookie
values are written to access logs. Responses are not stored in browser caches.

The wizard checks access periodically and keeps USB form drafts when a session
expires. Re-enter a valid code in the linked new tab, then resume. Revocation
blocks subsequent HTTP requests immediately; already downloaded source/firmware
cannot be recalled. Open-source licensing and recipients' AGPL rights remain
unchanged. Never use the gate as a device security or firmware authenticity claim.

## Verification and rollback

`npm test --prefix installer` includes offline gateway and wizard checks.
`python3 installer/test/fixture-server.py` serves the real wizard at loopback
port 8766 with a clearly labeled synthetic USB replacement. No hardware or
vendor request is made. The synthetic Owner password is `fixture-owner`.

Back up the private SQLite database using SQLite's backup API, not by copying a
live file. To roll back a website release, change `/srv/current`'s target while
keeping the gateway. If the gateway fails, use the maintenance page or keep the
site unavailable; do not restore an unprotected static server over real firmware.
