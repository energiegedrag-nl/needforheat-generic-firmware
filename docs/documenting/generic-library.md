# Generic library

In this section we describe how you can contribute to the [documentation of the needforheat-generic-firmware library](https://github.com/energiegedrag-nl/needforheat-generic-firmware/tree/main/docs), which is based on [MkDocs](https://www.mkdocs.org/).

## Prerequisites

To facilitate editing, you need Python 3 and:

* optionally the [GitHub Markdown Preview extension for Visual Studio Code](https://marketplace.visualstudio.com/items?itemName=bierner.github-markdown-preview)
   
## Previewing

To get a full preview of the [MkDocs](https://www.mkdocs.org/) generated content, you should:

* Open a command prompt and enter:
	```shell
	pip install mkdocs-material
	```
    On on Windows: `Windows-key + S`, select `Command Prompt` and type
    ```shell
	py -m pip install mkdocs-material
	```
* change the directory to the root folder of this project and start the server with the command
    ```shell
    mkdocs serve
    ```
* open a web browser on the URL indicated, usually http://127.0.0.1:8000/.

> Should you encounter issues you may try to replace `py -m <command>` in the above commands with:
>
> - `python -m <command>` 
> - `python3 -m <command>`
> - `<command>.py`
## Publishing

The site is built from `docs/` and `mkdocs.yml` on `main` by the *build-documentation* workflow and published on [GitHub Pages](https://energiegedrag-nl.github.io/needforheat-generic-firmware/). Change it with a pull request to `main`, like the README and TODO.

The pages describe the current state of the v3 line only: no history, no done items (those are in the git history and the release notes). When a change in `release/v3` changes what a developer needs to know, update the page in the same round. Open work goes in [TODO.md](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/TODO.md), not here.
