from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


class DirectScanPrefetchBoundsTests(unittest.TestCase):
    def test_prefetch_is_rearmed_and_batch_bounded(self) -> None:
        entry = (ROOT / "src/direct/root_scan_entry.cpp").read_text()
        self.assertIn("local.local_end_row = batch.end;\n    local.prefetch_started = false;", entry)
        for name in ("root_scan_cache.cpp", "root_scan_primitive_tree_mode.cpp"):
            execute = (ROOT / "src/direct" / name).read_text()
            self.assertNotIn("if (!gstate.entry_intervals && !lstate.selected_entries)", execute)
            self.assertIn("lstate.PrefetchEntry(gstate, entry, lstate.local_end_row);", execute)
            self.assertNotIn("gstate.file_scheduler ? lstate.local_end_row : gstate.total_rows", execute)

    def test_prefetch_uses_same_exact_selection_and_bounded_windows(self) -> None:
        local = (ROOT / "src/direct/root_scan_local_state.cpp").read_text()
        queue = (ROOT / "src/reader/root_basket_prefetch.cpp").read_text()
        self.assertIn("prefetch_branches, selected_entries,", local)
        self.assertIn("global.entry_intervals ? &*global.entry_intervals : nullptr", local)
        self.assertIn("NextSelectedEntry(local, global, basket_begin, basket_end)", queue)
        self.assertIn("basket.entry_begin >= basket_end", queue)
        self.assertIn("bytes > kEntryWindowBytes - window_bytes", queue)
        self.assertIn("POSIX_FADV_WILLNEED", queue)

    def test_dataset_uses_common_prefetch_scheduler(self) -> None:
        execute = (ROOT / "src/dataset/root_dataset_execution.cpp").read_text()
        state = (ROOT / "include/root4duckdb/dataset/root_dataset_local_state.hpp").read_text()
        queue = (ROOT / "include/root4duckdb/reader/root_basket_prefetch.hpp").read_text()
        self.assertIn("queue.StartEntries(begin, end, std::move(baskets));", execute)
        self.assertIn("local.planned_prefetch_queue->AdvanceEntry(entry)", execute)
        self.assertIn("previous = wanted.end;", execute)
        self.assertIn("unique.emplace(id,", execute)
        self.assertIn("ClipTaskEntries(global, task)", execute)
        self.assertNotIn("QueuePrefetchWindow", execute)
        self.assertNotIn("prefetch_window_", state)
        self.assertNotIn("TaskWindowSize", queue)

    def test_dataset_prefetch_call_preserves_implementation_ownership(self) -> None:
        source = (ROOT / "src/dataset/root_dataset_file.cpp").read_text()
        definition = re.compile(
            r"(?ms)^\s*(?:[\w:<>,~*&]+\s+)*\bRootBasketPrefetchQueue::"
            r"(?:~?RootBasketPrefetchQueue|[A-Za-z_]\w*|operator(?:\s+[\w:<>&*]+|[^\s(]+))"
            r"\s*\([^;{}]*\)\s*(?:const\s*)?(?:noexcept\s*)?(?:\x7b|=\s*(?:default|delete)\s*;)"
        )
        self.assertIn("RootBasketPrefetchQueue::Supports(local.file.get(), sparse)", source)
        self.assertIsNone(definition.search(source))
        self.assertIsNotNone(definition.search("bool RootBasketPrefetchQueue::Enabled() const {"))


if __name__ == "__main__":
    unittest.main()
