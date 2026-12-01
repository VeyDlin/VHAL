// The entry of every size program: it runs the step of the program four times and returns a value the compiler cannot fold, because the
// step is defined in another translation unit.


int SizeRun(int step);


int main() {
	int total = 0;
	for (int step = 0; step < 4; ++step) {
		total += SizeRun(step);
	}
	return total & 0xFF;
}
