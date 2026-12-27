# Design

## Context

This change is research, so there is no implementation to design. This document records how the survey was done, how the ideas were ranked, and how a recommendation leaves this change. The findings are in [survey.md](survey.md); the motivation is in [proposal.md](proposal.md).

## Goals / Non-Goals

**Goals:**

- Make each recommendation checkable: a source location in the skin, and one in Decenza.
- Keep the order explainable, so a later reader can disagree with it on the facts.
- Record what was ruled out and why.

**Non-Goals:**

- Designing or approving any recommendation.
- Copying code or artwork. Most of the skins are GPL-3.0 and Beanie states no license, so only ideas are taken.
- Reviewing OverDose, which was covered with issue [#2485](https://github.com/Kulitorum/Decenza/issues/2485).
- Judging Decaid itself.

## Decisions

**1. Read the source, do not run the skins.** Each skin was read at the commit listed in survey.md, along with its documentation and some screenshots. Every idea was then checked against Decenza's code, specs, archived changes and manual, because an idea is only worth listing if Decenza lacks it. Running all seven would have needed Decaid and a machine or simulator for each. The cost is that nothing here says how well a feature works in use.

**2. Rank by what the user notices, then by size.** In order: how many people it helps and how often, what it saves them when it does, then the size of the work and what could go wrong. Ranking by effort alone would have put **Load best** and the wake-day change at the top, though few people would notice them.

**3. A past decision outranks a good idea.** Where Decenza already decided against something, the idea goes under "Not recommended" with the decision cited. Where an idea would change a decision or an existing spec, its entry says so. That applies to 4 and 7.

**4. Each chosen recommendation gets its own change.** The items share no code, and several need spec deltas. Building them here would mix unrelated work in one pull request. Items 4 and 5 may share a change, since both are small bag changes. The alternative, one change per recommendation now, would create eleven plans before anyone has chosen one.

**5. A decision is recorded in one place.** The Status column in survey.md holds the result: **Declined** with the reason, or a link to the change that builds it. The matching task is ticked at the same time.

## Risks / Trade-offs

- [The skins and Decenza move on, and line numbers go stale] → Commits and dates are recorded. Recheck an entry before building from it.
- [An idea looks better in source than in use] → The change that builds it should look at the skin running, if how it feels matters to the design.
- [The list becomes a backlog nobody revisits] → This change stays open, with one task per recommendation, and is archived when each one is decided.
