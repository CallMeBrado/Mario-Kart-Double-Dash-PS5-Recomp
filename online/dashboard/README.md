# Player Logs integration

The game relay owns all review records and bans. This adapter adds a
signed-in **Race review & bans** link to the **mkdd-ps5** tab in Player
Logs. The two containers communicate through a Unix socket on a dedicated
volume. The dashboard has no access to the relay database or raw keys.

1. Build and start the game relay with the parent directory's Compose file.
   The `mkdd-race-control` volume must be created by the relay first.
2. Stage a copy of the current Player Logs `compose.yaml`,
   `app/server.py` and `app/static/index.html` in a private directory,
   preserving that layout. Keep the deployed files and image for rollback.
3. Run `python3 -B online/dashboard/integrate.py <staging-directory>`
   from this repository. Review the diff before replacing the files.
   The script also adds `app/kart_review.py` and `app/static/kart.html`.
   It requires the known Player Logs routes and will stop if those
   integration points change.
4. Rebuild the logs image with the updated app, validate Compose and
   restart the logs service. Keep its existing password, signing secret,
   data mount and reverse proxy configuration. Mount the control volume
   read-only at `/control` only in the dashboard. Never mount this volume
   into untrusted containers. Access to its socket permits ban decisions.
5. Check that signed-out requests to `/api/kart/review` return 401 and
   that a signed-in dashboard loads `/kart/review`. Use same-origin HTTPS
   and preserve the browser's Host header. No new public port is needed.

The dashboard uses the existing administrator session. State-changing
requests require JSON, a same-origin custom header, an explicit target
confirmation, and a reason when banning. Only isolated test profiles
should be used to exercise a ban. Run `python3 -B online/test_review.py`
to test both scopes, persistence, rejection and lifting in memory.

A console installation restriction applies to the random online
installation identity. It is independent of performance logging, local
saves and platform accounts. See [Online Play](../../docs/online.md) for
retention and verification limits.
