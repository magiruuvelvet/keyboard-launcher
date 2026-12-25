# Contribution Guidelines

Code conventions are listed in [docs/CONVENTIONS.md](./docs/CONVENTIONS.md).

## Commit authorship and contribution standards

Contributions are evaluated only on the quality of the code. The review is the same for code written by hand, with LLM assistance, or by an autonomous agent.

A human must author every commit, including its message. The `author` and `committer` fields must identify a real, individual person. They must never identify an LLM, agent, or automated system, regardless of the tool that creates the commit.

LLM and agent assistance during development is permitted. The human who operates the **tool** is the sole author of record and is fully responsible for all changes in the commit.

Use the `Co-authored-by` trailer only for human contributors.

## Issue and discussion standards

All content submitted to the project's tracker and discussion spaces must be written by a human. This includes, but is not limited to, titles, issue reports, feature requests, descriptions of proposed changes, review comments, forum posts, and replies.

You can use an LLM only to correct the grammar of text that you wrote, or to translate it. The result must have the same content as your original text.

These uses are **prohibited**, including for parts of a text:
- generating a report, description, comment, or reply with an LLM
- adding, expanding, or summarizing content with an LLM
- letting an agent write submissions or replies

Keep submissions short and specific:
- state the problem or request in the first sentence
- include only facts that a reader needs to understand or reproduce the problem
- do not add filler headings such as "Root cause", "What went wrong", "Investigation", or "Proposed fix"

Maintainers reserve the right to close or remove submissions that violate these rules.

## Disclosing LLM or agent assistance

To disclose assistance in a commit, add one trailer per tool to the commit message, with the model name and version: `Assisted-by: <model-name>-<version>`
