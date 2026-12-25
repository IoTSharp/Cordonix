# Cordonix privacy policy

This policy describes the Cordonix command-line application, its Model Context
Protocol (MCP) server, and the optional Windows integrations in version 0.9.1.

Cordonix runs under your operating system account. It does not require an
IoTSharp account or send usage analytics to IoTSharp. A tool can read personal
information and return it to the application that called it. **Check what
your MCP client shares with a model provider before granting it access to
files, screens or devices.**

## What a request can access

| Feature | Data used and where it goes |
| --- | --- |
| Files and programs | Cordonix can read file contents, paths, metadata, process command lines and program output to answer a request. Results go to the caller. Programs you run can also write files or contact other services under your account. |
| HTTP, SSH, SFTP and other connections | The selected servers or devices receive the requests, commands, messages or files needed for the operation. Responses can reach the caller. SFTP verification reads remote file contents back to your machine. |
| Screenshots and VNC | Window information and local or remote screen images may reveal private content. Captures are saved as PNG files at the requested locations. The supported VNC modes do not encrypt screen traffic. Use a trusted, protected connection. |
| Experimental Bluetooth phone tools | Depending on device permissions, the app can display or return device identifiers, contacts, calls, messages, verification codes and notifications. The permission check performs real reads. Sending a message or placing a call involves the paired phone, carrier and recipient. |

The MCP server exchanges requests and results with its client over standard
input and output. The client may retain them or send them to a remote model.
The client, external programs, network services and phone providers each
control their own handling and retention of that data.

Network tools with automatic proxy routing may try a local proxy on port
7890 or 1080 after a direct connection fails. A proxy can observe destinations
and unencrypted traffic. Select [direct routing](docs/local-proxy.md) to
disable that fallback. Use HTTPS for sensitive HTTP requests and verify
SSH host keys before connecting.

## Storage and controls

- In-memory workspace sessions end when closed or when the process exits.
  Files you save, downloads, screenshots and requested output logs remain
  on disk until removed. A remote upload can leave a partial file after an
  interruption. Manage remote copies on the destination system.
- Native SSH and SFTP can read a Windows credential or a local private key selected
  by the caller. The optional system OpenSSH client reads its own configuration,
  known hosts and identities, and may use the local agent or configured helpers.
  Only select trusted SSH profiles. Client diagnostics can include account names
  and file paths.
- After successful VNC authentication, Windows Credential
  Manager can retain a supplied password for the current user even if the
  screenshot fails. You can remove the entry in Credential Manager.
- Disconnect the phone, revoke permissions on the device or remove the
  Bluetooth pairing in Windows to stop further access. Removing a pairing
  does not erase copies already shared with a client or recipient.
- Use a trusted client and a least-privileged account. Limit access to the
  files and devices you need. A tool profile controls discovery only.

## Installation and updates

WinGet manages the portable package. Running the portable `cdx.exe --mcp`
directly does not start the separate Cordonix daily update check.

If you use the [Cordonix installer and launcher](docs/install-update.md),
the launcher checks for updates by default on the first launch of the day.
Release and download services such as GitHub and Gitee receive normal network
request data, including your IP address or the proxy's address and the
requested release or file. Update checks do not include your workspace,
screenshots or phone records. Settings, update status and pending downloads
are kept in the installation directory. For a default Windows installation,
run `cdx.exe --install --disable-auto-update` to turn off these checks.

## Questions

Contact the maintainers through [Cordonix issues](https://github.com/IoTSharp/Cordonix/issues)
using a description that omits personal data and credentials. For sensitive
reports, follow the [private reporting guidance](SECURITY.md).
