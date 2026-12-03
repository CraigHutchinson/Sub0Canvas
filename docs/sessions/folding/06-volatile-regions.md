# F6 volatile regions

Design in [FOLDING.md](../../FOLDING.md) sections 4.6 and 15. Requirements R-FOLD-14 and R-FOLD-30.

Use an anchored store record for a volatile region. It opens, folds and carries annotations as a marker region does. It stays out of the identity index.

Enforce the provisional edit bound in `applyWithinClaims`, alongside binding to in-text markers. An assigned or claiming writer must keep each contiguous edit
inside its assigned virtual region. Other writers may span the region. Refuse the whole edit and name the bound. Test both assignment and claim, movement
after a nonoverlapping edit, and an edit without a virtual bound.
