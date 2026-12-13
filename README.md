# hugin
A UI testing framework for Munin

## Optional Telnet automation

The `hugin` target supports local windows and read-only snapshots. It builds
without Telnet++. Configure with `-DHUGIN_WITH_TELNET=ON` to add
`hugin-telnet`. Supply Telnet++ 3 via `KazDragon::telnetpp` or its CMake
package. Link the plugin target to get both dependencies.

Install the options from `<hugin/remote.hpp>` on the existing Telnet++
session for each connection. Keep the options alive while the session is
receiving data. The [option 198 protocol](doc/telnet-automation-option.md)
defines ordering and inspection.

* On an authorised server, install `hugin::remote_server` and call
  `presented()` after each complete presentation. When `pending()` is true,
  deliver preceding input and finish its immediate effects before calling
  `complete()`. Pass the current Munin content if `inspecting()` is true.
* On a client, install `hugin::remote_client` and call `activate()`. Pass
  decoded terminal data from the session to `append()` in order. The commit
  callback receives completed output. Wait for `ready()` before sending keys,
  call `sync(true)` for inspection, and wait for `ready()` again before
  querying `hugin::session::from_snapshot(client.snapshot())`. Check for EOF
  and enforce a deadline in the driver.

The plugin checks the 1 MiB limit on assembled messages. Telnet++ buffers
subnegotiations before invoking an option, so this check cannot bound memory
used by an unfinished message. Use isolated test connections.
