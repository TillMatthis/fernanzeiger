# calendar

The hub sends `calendar` events for the calendars in the template's `calendars` registry. A widget may limit itself to some of them with `options.calendars` (ids). Colours come from the registry (`color.calendar`); `lime`, `amber` and `cream` take `ink` text.

**Today (`options.mode` `today`, or anything not the week).** The `surface` tile, label (`options.label`, else `Heute`) at `top + 30`, a 28 px `calendar` icon at the top right.

| Span | Content |
| --- | --- |
| 1×1 | `N Termine` (`1 Termin`) in `semi` 28 px at `bottom − 36`. |
| n×1 | The next event that has not ended: a 6 px colour bar, the summary in `semi` 22 px at `top + 78`, and `07:45 · Schule` (time, or `Ganztägig`, and the calendar's label) in `mono` 16 px at `bottom − 20`. `Keine Termine` when there is none. |
| two rows | Up to four of today's events, timed ones first, each in a row of at most 72 px: bar, summary in `semi` 18 px, time and label in `mono` 14 px. |

**Week (`options.mode` `week`, or a widget of at least 6×4).** The title in `display` 32 px at the top left: the page title, or the selected calendar's `title`. Filter pills at the top right, 156 px wide, 4 px apart: `Alle`, then one per calendar with a 6 px dot in its colour (ringed in `ink` when active). Seven day headers Monday to Sunday at `top + 88`, today in an `accent` box. An hour grid from `options.hours` (default 7 to 21) with a line and a label (`mono` 13 px) every two hours. Timed events as boxes in their colour (radius 8, at least 28 px high), side by side where they overlap, summary in `semi` `label`.

**Filter.** A tap on a pill selects it. The page's `options.filter_reset` (`leave_page`, `idle`) puts it back to `options.default_filter` when the page is left or the panel goes idle.
