# Network installer · redistribution notes

The project's own contributions are covered by the repository's MIT license. The Windows packages contain third-party libraries. Their terms and notices are retained separately in the `licenses` directory of each package. The distribution does not include a vendor firmware image, an SSH server or a production host.

- SSH.NET 2026.0.1, Renci and contributors, MIT. [NuGet](https://www.nuget.org/packages/SSH.NET/2026.0.1) · [Upstream license](https://github.com/sshnet/SSH.NET/blob/eaa52dba9555ca1ce57972557277c46733987dc5/LICENSE). The license text is included in `SSH.NET-LICENSE.txt` and redistributed as `licenses/SSH.NET.txt`.
- BouncyCastle.Cryptography 2.7.0, The Legion of the Bouncy Castle Inc., MIT. The upstream license is included in `licenses/BouncyCastle.Cryptography-LICENSE.md`.
- Microsoft.Bcl, Microsoft.Extensions and System assemblies: © Microsoft Corporation. All rights reserved. MIT, .NET Foundation and contributors. See `licenses/Microsoft.Bcl.AsyncInterfaces-LICENSE.TXT` and the accompanying notices in `licenses/`. The locked package list records every exact version and SHA-256 digest.
- The Windows .NET Framework is a prerequisite. Python, the C# compiler and Paramiko are used only for building or testing; they are not included.
- Product and manufacturer names identify the intended compatibility targets only. This is an independent software project.
