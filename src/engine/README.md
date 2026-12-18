# Engine

This directory is a placeholder. No engine code exists yet.

The future `reflect.engine` module will hold the single, format-agnostic
engine. It will not know which formats exist and will not import a format
module.

Open questions:

- Which concepts are format-neutral?
- Does the engine own a document model, a cursor, or both?
- How do formats connect to the engine without a reverse dependency?

These questions are documented before any implementation starts.
