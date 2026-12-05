# Security Policy

## Supported Versions

Only the latest release on the `main` branch receives security updates.

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities (such as path traversal in torrent/HTTP filenames, native messaging IPC bypasses, or remote code execution).

Instead, report vulnerabilities privately via GitHub **Security Advisories** (`Security` tab -> `Report a vulnerability`) with:
- A clear description of the vulnerability and affected component (`src/ipc/`, `src/torrent/`, `src/direct/`, `extension/`, or installer).
- Step-by-step reproduction details or a minimal proof of concept.
- Suggested fix, if you have one.

We aim to acknowledge reports within 48 hours and publish a fix before public disclosure.
