# ATPG integration with the PFS fault simulator

## **Context**

The ATPG implementation previously called `FaultSimulator::simulate_batch_subset(batch, remaining)`. That API returned a detection mask for each selected evaluated fault. Each set bit identified a pattern in the batch that detected that fault.

The current `FaultSimulator` API exposes `simulate(vectors, drop_faults)`, which returns `FaultSimResult` for every position in `FaultSet::evaluated_ids`. The ATPG call sites now use `simulate(batch, false)` and consult only the entries for faults they are currently processing.

## **Affected ATPG code**

- The random and seed-vector phase uses detection results to mark faults in `remaining` as detected and keep useful patterns.
- The PODEM phase simulates one generated pattern and checks whether it detects faults in the active tail.

## **Behavior intended by the replacement**

For the seed and random batch path, ATPG checks each remaining fault's `detecting_vectors`. A nonempty list means the fault was detected. The vector indices mark which patterns from the candidate batch should be retained.

For the one-pattern PODEM path, the batch contains one candidate vector. ATPG checks each active fault's `detected` flag in the returned result.

## **Limitation and risk**

The replacement simulates all evaluated faults on each call, even though ATPG only needs results for a subset. The intended detection decisions are equivalent for the faults ATPG checks, but the broader simulation can add work, especially during random batches and repeated PODEM simulations. Results also include faults ATPG may already have classified; the caller must update status only for its active subset.

## **Recommended follow-up for the ATPG owner**

1. Review whether the adaptation preserves the old behavior for every caller, including which patterns are retained.
2. Measure the performance impact on representative circuits.
3. If the overhead is significant, add a subset-simulation API that accepts selected positions from `FaultSet::evaluated_ids` and returns the per-fault detecting pattern indices or masks.

The adaptation was not validated by running the tests.
