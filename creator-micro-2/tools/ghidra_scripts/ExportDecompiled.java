// Names functions from a TSV, adds the ESP32-S3 ROM as a labelled block, then writes
// the decompiled C of every function to one file plus an index.
//
// Script arguments: <names.tsv> <func-starts.txt> <output directory>
//   names.tsv         address <TAB> kind <TAB> name <TAB> comment   (see tools/make_names.py)
//   func-starts.txt   one hex address per line; functions Ghidra missed are created here
//@category Export

import java.io.BufferedWriter;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.decompiler.parallel.DecompileConfigurer;
import ghidra.app.decompiler.parallel.DecompilerCallback;
import ghidra.app.decompiler.parallel.ParallelDecompiler;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSpace;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;
import ghidra.util.task.TaskMonitor;

public class ExportDecompiled extends GhidraScript {

	private AddressSpace space;
	private Memory mem;

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		if (args.length < 3) {
			printerr("usage: ExportDecompiled.java <names.tsv> <func-starts.txt> <outdir>");
			return;
		}
		File namesFile = new File(args[0]);
		File startsFile = new File(args[1]);
		File outDir = new File(args[2]);
		outDir.mkdirs();
		space = currentProgram.getAddressFactory().getDefaultAddressSpace();
		mem = currentProgram.getMemory();

		addBlock("rom_code", 0x40000000L, 0x60000L, true);
		addBlock("rom_data", 0x3ff00000L, 0x20000L, false);

		int created = 0;
		for (String line : Files.readAllLines(startsFile.toPath())) {
			line = line.trim();
			if (line.isEmpty()) {
				continue;
			}
			Address a = space.getAddress(Long.parseLong(line, 16));
			MemoryBlock b = mem.getBlock(a);
			if (b == null || !b.isInitialized() || getFunctionAt(a) != null) {
				continue;
			}
			if (getFunctionContaining(a) != null) {
				continue; // already inside a function body Ghidra built; leave its judgement alone
			}
			if (getInstructionAt(a) == null) {
				disassemble(a);
			}
			if (getInstructionAt(a) != null && createFunction(a, null) != null) {
				created++;
			}
		}
		println("functions created from start list: " + created);
		analyzeChanges(currentProgram);

		int named = 0, romNamed = 0, commented = 0;
		for (String line : Files.readAllLines(namesFile.toPath(), StandardCharsets.UTF_8)) {
			String[] f = line.split("\t", -1);
			if (f.length < 4) {
				continue;
			}
			Address a = space.getAddress(Long.parseLong(f[0], 16));
			String kind = f[1], name = f[2], comment = f[3];
			try {
				if (kind.equals("rom") || kind.equals("romdata")) {
					if (mem.getBlock(a) == null) {
						continue;
					}
					Function fn = kind.equals("rom") ? createFunction(a, name) : null;
					if (fn == null) {
						createLabel(a, name, true, SourceType.IMPORTED);
					}
					romNamed++;
					continue;
				}
				Function fn = getFunctionAt(a);
				if (fn == null) {
					continue;
				}
				if (!name.isEmpty()) {
					fn.setName(name, SourceType.USER_DEFINED);
					named++;
				}
				if (!comment.isEmpty()) {
					fn.setComment(comment);
					commented++;
				}
			}
			catch (Exception e) {
				printerr("name " + f[0] + " " + name + ": " + e.getMessage());
			}
		}
		println("named: " + named + ", commented: " + commented + ", rom symbols: " + romNamed);

		List<Function> todo = new ArrayList<>();
		for (Function fn : currentProgram.getFunctionManager().getFunctions(true)) {
			MemoryBlock b = mem.getBlock(fn.getEntryPoint());
			if (b != null && b.isInitialized() && b.isExecute()) {
				todo.add(fn);
			}
		}
		println("decompiling " + todo.size() + " functions");

		DecompilerCallback<String[]> callback =
			new DecompilerCallback<>(currentProgram, new DecompileConfigurer() {
				@Override
				public void configure(DecompInterface d) {
					DecompileOptions opts = new DecompileOptions();
					opts.grabFromProgram(currentProgram);
					d.setOptions(opts);
					d.toggleCCode(true);
					d.toggleSyntaxTree(false);
					d.setSimplificationStyle("decompile");
				}
			}) {
				@Override
				public String[] process(DecompileResults r, TaskMonitor m) throws Exception {
					Function fn = r.getFunction();
					DecompiledFunction df = r.getDecompiledFunction();
					String c = df == null ? null : df.getC();
					return new String[] { fn.getEntryPoint().toString(), c, r.getErrorMessage() };
				}
			};
		callback.setTimeout(60);
		List<String[]> results;
		try {
			results = ParallelDecompiler.decompileFunctions(callback, todo, monitor);
		}
		finally {
			callback.dispose();
		}
		results.sort(Comparator.comparing(x -> x[0]));

		int ok = 0, failed = 0;
		File cFile = new File(outDir, "decompiled.c");
		File idxFile = new File(outDir, "functions.tsv");
		try (BufferedWriter c = Files.newBufferedWriter(cFile.toPath(), StandardCharsets.UTF_8);
				BufferedWriter idx = Files.newBufferedWriter(idxFile.toPath(), StandardCharsets.UTF_8)) {
			idx.write("address\tname\tbytes\tstatus\tcomment\n");
			for (String[] r : results) {
				Address a = space.getAddress(Long.parseLong(r[0], 16));
				Function fn = getFunctionAt(a);
				String comment = fn.getComment() == null ? "" : fn.getComment().replace('\n', ' ');
				long size = fn.getBody().getNumAddresses();
				boolean good = r[1] != null;
				if (good) {
					ok++;
				}
				else {
					failed++;
				}
				idx.write(r[0] + "\t" + fn.getName() + "\t" + size + "\t" + (good ? "ok" : "failed") +
					"\t" + comment + "\n");
				c.write("\n// ===== " + r[0] + "  " + fn.getName() + "  (" + size + " bytes)\n");
				if (!comment.isEmpty()) {
					c.write("// " + comment + "\n");
				}
				if (good) {
					c.write(r[1]);
				}
				else {
					c.write("// decompilation failed: " + r[2] + "\n");
				}
			}
		}
		println("decompiled ok: " + ok + ", failed: " + failed);
		println("wrote " + cFile + " and " + idxFile);
	}

	private void addBlock(String name, long start, long size, boolean exec) {
		try {
			Address a = space.getAddress(start);
			if (mem.getBlock(a) != null) {
				return;
			}
			MemoryBlock b = mem.createUninitializedBlock(name, a, size, false);
			b.setRead(true);
			b.setWrite(false);
			b.setExecute(exec);
		}
		catch (Exception e) {
			printerr("block " + name + ": " + e.getMessage());
		}
	}
}
