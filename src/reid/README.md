# Colour-histogram Re-ID

Vision supplies RGB888 crops through `vision_to_reid`. The worker learns
two normalized colour histograms from the selected person, one for each half
of the crop. The HSV bins and Bhattacharyya similarity come from the
standalone tracker. The worker updates the reference from similar crops of
the selected ID and starts over when a different person is selected. A
cleared selection (`PERSON_ID_NONE`) keeps the reference, and nothing is
published while Vision has no target.

When the selected ID is absent, the worker compares the visible crops with
the saved reference. It publishes the best candidate through
`reid_to_vision` with the original target ID, candidate ID, frame, score,
and match flag. The initial acceptance settings are a score of at least
0.72 and a lead of at least 0.08 over the next candidate, if present.
The score measures appearance similarity. Similar clothing and lighting
changes can make colour-only identification unreliable.

Vision keeps the target ID for `TARGET_LOST_FRAMES` (45 frames) after it
disappears, so a match is only useful inside that window. Vision accepts a
match only while the target is missing and only if it's at most 4 frames old.
Re-ID reads `vision_to_reid` with `mailbox_read_latest()` and turns the crops
into signatures straight away, well inside the crop-buffer lifetime in
`vision_to_reid.h`. Vision's crops are the torso region below each person's tag
(the tag is in the top part), not the tag itself.

## Run the mailbox test

It's part of the host tests:

```sh
cmake --build build-host && ctest --test-dir build-host -R reid --output-on-failure
```

The test learns a target from the fake Vision generator, rejects a
distractor, and recovers the target under ID 42. It also checks that an
ambiguous match is rejected, that nothing is published while Vision has no
target, and that selecting someone else replaces the reference. The test
ends with `PASS: Re-ID mailbox test`.
