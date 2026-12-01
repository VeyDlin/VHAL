// The baseline of the compensation size probes: a SizeRun with no block, so that the table gives the cost of the block alone.
float SizeRun(float target, float dt) {
	return target + dt;
}
