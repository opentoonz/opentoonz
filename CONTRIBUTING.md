# How to contribute

This document describes some points about the contribution process for OpenToonz.

## Pull-requests

The OpenToonz organization loves any kind of contributions, such as fixing typos and code refactoring.
If you fixed or added something useful to OpenToonz, please send pull-requests to us.
We will first review the request, then we will accept it, add comments for rework, or decline it.

### Workflow

0. `fork` OpenToonz to your GitHub account from `opentoonz/opentoonz`.
  - (use the `fork` button at the https://github.com/opentoonz/opentoonz)
0. `clone` the repository.
  - `git clone git@github.com:your-github-account/opentoonz.git`
  - `git remote add upstream https://github.com/opentoonz/opentoonz.git`, additionally.
0. modify the codes.
  - `git checkout -b your-branch-name`
    - `your-branch-name` is a name of your modifications, for example,
      `fix/fatal-bugs`, `feature/new-useful-gui` and so on.
  - fix codes, then test them.
  - `git commit` them with good commit messages.
0. `pull` the latest changes form the `master` branch of the upstream.
  - `git pull upstream master` or `git pull --rebase upstream master`.
  - apply [clang-format 14](https://clang.llvm.org/docs/ClangFormat.html) with `toonz/sources/.clang-format`.
    - CI uses `clang-format-14` to check C/C++ lines added or modified by the pull request.
      It compares the PR head with its merge base so changes made only on the target branch
      are excluded. Other versions of clang-format may produce different results.
    - Trailing whitespace, mixed tabs and spaces in indentation, and identifiable
      block indentation errors on changed lines fail the check. Other formatting
      differences (including alignment and wrapping) are suggestions.
    - When clang-format suggests edits, download `clang-format-patch` from the
      **clang-format Check** workflow run. Extract it at the repository root,
      review the diff, then run `git apply --check clang-format.patch` followed
      by `git apply clang-format.patch`. Check the result before committing.
      The formatter can adjust adjacent lines and may leave some issues for manual repair.
    - To install version 14.0.6 with Python: `python -m pip install clang-format==14.0.6`.
    - For a PR targeting `master`, run `git fetch upstream` from the repository root.
      With your source changes committed or staged, format the changed lines in Git Bash or PowerShell with
      `git clang-format --binary clang-format --style=file "$(git merge-base upstream/master HEAD)" -- toonz/sources`.
    - If your executable is named `clang-format-14`, use `--binary clang-format-14` instead.
    - If `git clang-format` skips a path containing spaces, use the line ranges from the CI log
      directly, for example `clang-format -i --style=file --lines=10:15 "toonz/sources/my file.cpp"`.
  - `git commit` them.
  - `git push origin your-branch-name`.
0. make a pull request.

## Bugs

If you find bugs, please report details about them using [issues](https://github.com/opentoonz/opentoonz/issues).
Please include information needed to reproduce the bug, including the operating system 
and information directly relating to the issue. Links to screen captures of what is 
observed on screen or video of specific steps to produce the problem are very helpful.  
Then we will try to reproduce the bugs and fix them.
Unfortunately, bugs can sometimes only be reproduced in your own environment, 
so we cannot reproduce them. 
If you believe you can fix the bug, please submit a pull request.

## Features

If you had an idea about a new feature, please implement it and send a pull request to us.
If you cannot implement the feature, please open a topic on the [Google Group Page](https://groups.google.com/forum/#!forum/opentoonz_en).
It enables us to discuss implementations of the feature there.
Feature requests posted on GitHub without an active developer or funding will be closed 
to keep the issue tracker from becoming cluttered with unfulfilled feature requests.

## Translations

Translation sources (`.ts`) are in `toonz/sources/translations`. Contributors can
edit them with Qt Linguist and submit a PR, or attach the updated files to an
issue/discussion for a maintainer to integrate. A full application build is not
required to contribute wording. Share editable sources; compiled `.qm` files are
optional test artifacts unless a maintainer requests them.

See [Contributing and maintaining translations](toonz/sources/translations/README.md)
for the two workflows: sharing translations, and reviewing/merging/updating them.
The guide includes existing Qt Linguist, shell-script, and CMake/Visual Studio
processes, validation, runtime paths, and packaging checks.
