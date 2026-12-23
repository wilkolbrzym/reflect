# Security policy

## Supported versions

Reflect is experimental and has no releases. Only the current `main` branch is
supported.

## Reporting a vulnerability

Do not open a public issue for a suspected vulnerability.

Use GitHub's private vulnerability reporting:

1. Open the repository's **Security** tab.
2. Choose **Report a vulnerability**.
3. Include the affected commit, compiler, platform, and a minimal reproduction.

If private reporting is unavailable, contact the maintainer directly on GitHub
to arrange a private channel before sharing details.

## Scope

Relevant reports include:

- Memory safety defects and undefined behavior in the engine or JSON modules.
- Parser denial of service through pathological input.
- Incorrect validation that accepts or rejects input unsafely.
- Build or CI supply-chain weaknesses.
- Accidental disclosure of credentials or private data.

The parser is experimental and has not been fuzzed yet. Reports about
malformed input handling are welcome.

## Automated security

- Dependabot alerts and security updates are enabled for GitHub Actions and the
  CI CMake requirement.
- CodeQL code scanning runs on `main` and on pull requests labeled `codeql`,
  covering actions, C/C++, and Python.
- Secret scanning and push protection are enabled; private vulnerability
  reporting is available through the repository's **Security** tab.

## Response

The maintainer will acknowledge a report, assess it, and coordinate a fix and
disclosure timeline. Please allow time for a fix before publishing details.
