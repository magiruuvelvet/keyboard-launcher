## General yapping

LLMs are a controversial technology, but I'm not completely opposed to them. If used correctly under constant supervision and intervention (I would call this *"non-agentic"* or *"anti-agentic"*), an experienced software engineer can build great software with this technology. One of the primary issues I have with LLMs is software licensing, especially in open-source projects, which is a reason this project has none. In terms of licensing there might be anything in this codebase. In projects that require a proper license, LLMs are problematic and should be taken with the same grain of salt as copy-pasting code from Stack Overflow or other random internet sources (assuming this is still a thing in *current year*).

I designed the project structure and architecture, picked the libraries and testing framework and defined the specifications and contracts for the LLM. The LLM wrote the full specifications based on my definitions and I proofread and corrected them. The LLM then "just" wrote the code under my constant supervision. To make management and development easier I also defined a planning and progress reporting framework the LLM had to constantly track and follow.

It took me several iterations to get planning (specifications) and progress reporting right. LLMs love generating meaningless and substance-less text walls. Prompting that away without losing essential information was a lot of trial-and-error and I'm still not happy with the results. The absolute worst to generate with an LLM is the project README. LLMs love to overformat and overexplain shit to a point that looking at the README is completely worthless. There are too many projects out there with such a worthless README these days. The README of this project is only partially LLM generated. I had to adjust quite some weird phrasings and remove odd filler text and bogus claims. Even with strict prompting I'm still baffled how LLMs constantly invent bogus claims out of thin air.

For code comments, the LLM had to follow strict guidelines regarding phrasing, density and existence (what gets a comment and what not). This is hard to calibrate right and I'm not really happy with the current code comments in the codebase. Some comments have odd phrasing or weird formatting. I only corrected some code comments as I got tired dealing with LLM generated gobbledygook. At this stage having no code comments at all would probably be better. I think the core problem is that LLMs *"want"* to generate whole sentences and explain everything in utter detail, and get *"confused"* when they need to write just keywords or bare phrases.

Unit testing is another pain point with LLMs. Without strict testing guidelines the LLM creates meaningless verification tests for almost everything, as in "test count is a goal" (*more tests are better, right?*). I'm still experimenting with ideal testing guideline prompts. The unit tests in this codebase still contain some meaningless tests the LLM *"deemed important"* to exist. It's not that bad as in another LLM assisted application (also a field test) I'm working on though, which had far more pointless and even redundant test cases.

In my opinion, after developing a non-trivial project with an LLM (and still working on a second project), I think "vibe coders" have no future. I you don't understand software engineering fundamentals you will only produce dysfunctional slop sooner rather than later. The constant interventions I had to make require understanding the programming language and technologies you are working with. This mindset is why I chose C++, because its a language I understand.

## Keyboard Launcher

There are a bunch of keyboard launchers out there, all with their own strengths, quirks and limitations. I started this project because I have a very specific vision of how **my** keyboard launcher must look and function. The LLM probably took a lot of existing concepts from other launchers out of its training data. I don't really care about that. All features that exist in this launcher are features I decided on consciously.

- the launcher itself is only a "framework" and implements nothing useful in terms of real-world features
- literally all real-world features are provided by plugins
- plugins are shared libraries **only**, never compiled into the host binary
- plugin activation is defined by the host (and as a consequence by the user), not the plugin. the plugin has to cope with user-provided triggers
- prefix triggers, PCRE2 regex triggers and `any` triggers (any and all input activates the plugin)
  (screw ECMAScript and Go regex syntax)
- list and grid layouts in the UI. some features do look better as grid, like a video gallery
- multiple actions per item. the action menu opens/closes with a single `Alt` tap (as opposed to holding it) and the context `Menu` key
- optional `Tab` completion per item
- item activation with different outcomes: "hide window" (default), "keep window shown, but start a new generation", "keep results"
- programs start fully detached without becoming a child process of the host
- i18n in the plugin ABI instead of every plugin reinventing translations
- lazy plugin actions (like copy to clipboard after some plugin internal logic ran first)
- YAML-based configuration
- UI toolkit other than GTK (I dislike GTK for multiple reasons)
- no cosmetic animations, sharp corners everywhere (as opposed to current UI design trends)
