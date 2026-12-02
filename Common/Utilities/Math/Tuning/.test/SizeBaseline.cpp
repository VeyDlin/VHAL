// The baseline of the tuning rule size probes: a SizeRun that returns its target and no arithmetic, so that the table gives the cost of
// the rules alone. An addition here would pull a soft-float routine into the baseline that a rule may not use.
float SizeRun(float target, float dt) {
	(void)dt;
	return target;
}
