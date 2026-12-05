# Security

Switch It Up reads files that people share with each other: WAV samples and
project files. A file must never be able to crash the app, read or write
memory it should not, or reach outside the app's own folder on the SD card.
If you find a way to do any of that, please treat it as a security issue.

## Reporting

Please do not open a public issue for a security problem. Use
[private vulnerability reporting](https://github.com/baktakt/switch-it-up/security/advisories/new)
instead. Include the file that triggers the problem, or the steps to make
one, and the version of the app.

This is a hobby project without a response-time guarantee, but reports are
read and a fix for a confirmed problem goes into the next release.

## Supported versions

Only the latest release gets fixes.
