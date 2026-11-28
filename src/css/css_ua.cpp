// CZO Engine — CSS: domyślny arkusz przeglądarki (wzorowany na sekcji "Rendering" specyfikacji WHATWG HTML).
#include "css_internal.h"

namespace gm {

const std::string& StyleEngine::userAgentCss() {
    static const std::string css = R"CSS(
html, address, blockquote, body, center, dialog, div, figure, figcaption, footer, form, header, hr,
legend, listing, main, p, plaintext, pre, search, xmp, article, aside, h1, h2, h3, h4, h5, h6, hgroup,
nav, section, dir, dd, dl, dt, menu, ol, ul, details, summary, fieldset, optgroup, frameset, frame { display: block; }

[hidden], area, base, basefont, datalist, head, link, meta, noembed, noframes, param, rp, script, style,
template, title, iframe, video, audio, canvas, object, embed, applet, source, track, map, frame, frameset,
dialog:not([open]), input[type=hidden], slot, svg defs, math annotation { display: none; }
[hidden=until-found] { display: none; }
noscript { display: block; }
li { display: list-item; }
summary { display: list-item; list-style: disclosure-closed inside; }
details[open] > summary { list-style-type: disclosure-open; }
details:not([open]) > :not(summary) { display: none; }

html { color: #000; font-family: "Segoe UI", sans-serif; font-size: 16px; line-height: normal; }
body { margin: 8px; }

address, blockquote, center, dialog, div, figure, figcaption, footer, form, header, hr, legend, listing,
main, p, plaintext, pre, search, xmp { unicode-bidi: isolate; }

p, dl, multicol { margin-top: 1em; margin-bottom: 1em; }
dd { margin-left: 40px; }
blockquote, figure { margin: 1em 40px; }
address { font-style: italic; }
listing, plaintext, pre, xmp { font-family: Consolas, monospace; white-space: pre; margin-top: 1em; margin-bottom: 1em; }
dialog[open] { display: block; position: absolute; left: 0; right: 0; margin: auto; border: solid; padding: 1em;
               background-color: #fff; color: #000; width: fit-content; }
center { text-align: center; }

article, aside, h1, h2, h3, h4, h5, h6, hgroup, nav, section { unicode-bidi: isolate; }
h1 { margin-top: 0.67em; margin-bottom: 0.67em; font-size: 2em; font-weight: bold; }
h2 { margin-top: 0.83em; margin-bottom: 0.83em; font-size: 1.5em; font-weight: bold; }
h3 { margin-top: 1em; margin-bottom: 1em; font-size: 1.17em; font-weight: bold; }
h4 { margin-top: 1.33em; margin-bottom: 1.33em; font-size: 1em; font-weight: bold; }
h5 { margin-top: 1.67em; margin-bottom: 1.67em; font-size: 0.83em; font-weight: bold; }
h6 { margin-top: 2.33em; margin-bottom: 2.33em; font-size: 0.67em; font-weight: bold; }
:is(article, aside, nav, section) h1 { margin-top: 0.83em; margin-bottom: 0.83em; font-size: 1.5em; }
:is(article, aside, nav, section) :is(article, aside, nav, section) h1 { margin-top: 1em; margin-bottom: 1em; font-size: 1.17em; }

dir, menu, ol, ul { padding-left: 40px; margin-top: 1em; margin-bottom: 1em; }
ol { list-style-type: decimal; }
ul, menu, dir { list-style-type: disc; }
:is(dir, menu, ol, ul) :is(dir, menu, ol, ul) { margin-top: 0; margin-bottom: 0; }
:is(dir, menu, ul) :is(dir, menu, ul) { list-style-type: circle; }
:is(dir, menu, ol, ul) :is(dir, menu, ul) :is(dir, menu, ul) { list-style-type: square; }
ol[type="1"], li[type="1"] { list-style-type: decimal; }
ol[type=a s], li[type=a s] { list-style-type: lower-alpha; }
ol[type=A s], li[type=A s] { list-style-type: upper-alpha; }
ol[type=i s], li[type=i s] { list-style-type: lower-roman; }
ol[type=I s], li[type=I s] { list-style-type: upper-roman; }

table { display: table; box-sizing: border-box; border-spacing: 2px; border-collapse: separate; text-indent: 0; }
caption { display: table-caption; text-align: center; }
colgroup { display: table-column-group; }
col { display: table-column; }
thead { display: table-header-group; vertical-align: middle; }
tbody { display: table-row-group; vertical-align: middle; }
tfoot { display: table-footer-group; vertical-align: middle; }
tr { display: table-row; vertical-align: inherit; }
td, th { display: table-cell; vertical-align: inherit; padding: 1px; }
th { font-weight: bold; text-align: center; }
td { vertical-align: middle; }
table > tr { vertical-align: middle; }

hr { color: gray; border-style: inset; border-width: 1px; margin: 0.5em auto; overflow: hidden; }
fieldset { margin-left: 2px; margin-right: 2px; border: groove 2px ThreeDFace; padding: 0.35em 0.75em 0.625em; min-width: min-content; }
legend { padding-left: 2px; padding-right: 2px; }

b, strong { font-weight: bold; }
i, cite, dfn, em, var, address { font-style: italic; }
u, ins { text-decoration: underline; }
s, strike, del { text-decoration: line-through; }
code, kbd, samp, tt { font-family: Consolas, monospace; }
big { font-size: larger; }
small { font-size: smaller; }
sub { vertical-align: sub; font-size: smaller; }
sup { vertical-align: super; font-size: smaller; }
sub, sup { line-height: normal; }
mark { background-color: yellow; color: black; }
abbr[title], acronym[title] { text-decoration: underline; }
nobr { white-space: nowrap; }
wbr { white-space: normal; }
q::before { content: open-quote; }
q::after { content: close-quote; }
br { display: inline; }
ruby { display: ruby; }
rt { display: ruby-text; font-size: 50%; }

a:link, a:visited { color: #0645ad; text-decoration: underline; }
a:link:active, a:visited:active { color: #ee0000; }

img, picture { display: inline; }
img { box-sizing: content-box; }

input, select, button, textarea { display: inline-block; font-size: 13.333px; font-weight: normal;
    font-family: "Segoe UI", sans-serif; color: #000; letter-spacing: normal; word-spacing: normal;
    line-height: normal; text-transform: none; text-indent: 0; text-align: start; }
input { border: 2px inset #767676; padding: 1px 2px; background-color: #fff; }
input[type=text], input[type=search], input[type=email], input[type=url], input[type=password], input[type=tel],
input[type=number], input:not([type]) { border: 1px solid #767676; border-radius: 2px; padding: 2px 3px; }
input[type=checkbox], input[type=radio] { border: none; padding: 0; margin: 3px 3px 3px 4px; width: 13px; height: 13px; }
input[type=image] { border: none; padding: 0; }
input[type=submit], input[type=reset], input[type=button], button {
    padding: 1px 6px; border: 1px solid #767676; border-radius: 3px; background-color: #efefef; text-align: center; }
textarea { border: 1px solid #767676; padding: 2px; background-color: #fff; white-space: pre-wrap; font-family: Consolas, monospace; }
select { border: 1px solid #767676; border-radius: 3px; padding: 1px 2px; background-color: #fff; }
option { display: block; white-space: nowrap; }
select option, select optgroup { display: none; }
optgroup { font-weight: bold; }
meter, progress { display: inline-block; width: 10em; height: 1em; }
label { cursor: default; }

@media (prefers-color-scheme: dark) {
}
)CSS";
    return css;
}

}  // namespace gm
