// Pre-analysis options for the stripped ESP32-S3 app.
//
// Ghidra's "discovered non-returning functions" heuristic wrongly marks ordinary
// functions (for example the timer read at 0x40379a00) as never returning, which cuts
// the pseudocode of every caller short. Turn the heuristic off; calls to the real
// abort-style functions then simply show the unreachable code after them.
//@category Analysis

import ghidra.app.script.GhidraScript;

public class SetAnalysisOptions extends GhidraScript {
	@Override
	public void run() throws Exception {
		setAnalysisOption(currentProgram, "Non-Returning Functions - Discovered", "false");
	}
}
