// SPDX-License-Identifier: BSD-2-Clause
// Pictures without a copy (xnu/graphics/PIEMacScanout.cpp) against a made-up GPU, display and WindowServer that do things at
// random moments. What must always hold: the display never shows a picture that is being drawn, never goes back to an older
// one, and the last picture asked for is on the screen in the end. Run by run.sh.
#include "PIEMacScanout.cpp"
#include <deque>
#include <random>

uint8_t gMemory[80 << 20];
uint32_t gRegisters[0x8000 / 4];
uint64_t gTime, gPool[2] = {8 << 20, 11 << 20};    // three pictures, the pointers and four own buffers of 1 MB each
int gLocked;
std::string gInfo;

static constexpr uint32_t kWide = 640, kHigh = 32, kPitch = 2560, kBytes = kPitch * kHigh, kFramebuffer = 64 << 20, kFirmwareList = 100;
static uint32_t gChannel, gPlace;               // which output, and where on it the firmware's layer is
static unsigned gFrames, gPictures, gStages, gFailed, gPointers, gOwn;
static uint32_t gNumber;                        // of the newest picture
static std::mt19937 gRandom;

#define CHECK(what, ...) do { if (!(what)) { printf("FAIL line %d: %s: ", __LINE__, #what); printf(__VA_ARGS__); puts(""); exit(1); } } while (0)
static bool chance(unsigned percent) { return gRandom() % 100 < percent; }

static uint32_t *pixelsAt(uint64_t at) { return reinterpret_cast<uint32_t *>(gMemory + at); }

// All of a picture has one number as its colour, so a half finished one is seen.
static uint32_t
numberOf(const uint32_t *p, uint32_t rowWords, uint32_t wide, uint32_t high)
{
	for (uint32_t y = 0; y < high; y++) {
		for (uint32_t x = 0; x < wide; x += wide - 1) {
			CHECK((p[y * rowWords + x] & 0xffffff) == (p[0] & 0xffffff), "row %u is of picture %u, row 0 of %u", y, p[y * rowWords + x] & 0xffffff, p[0] & 0xffffff);
		}
	}
	return p[0] & 0xffffff;
}

static struct Shown {
	uint32_t number, pointer, x, y, picture;        // picture: address
} gShown;

// What the hardware reads through a frame.
static Shown
scan()
{
	const uint32_t *w = gRegisters + kList / 4 + gRegisters[(kActive + 4 * gChannel) / 4];
	Shown now = {};
	CHECK((w[0] & 0xff000000) == (kValid | 8 << 24), "first word %08x", w[0]);
	CHECK(w[1] == gPlace && w[3] == (kHigh << 16 | kWide) && (w[7] & 0xffff) == kPitch, "layer %08x %08x %08x", w[1], w[3], w[7]);
	now.picture = w[5] & 0x3fffffff;
	CHECK(now.picture == kFramebuffer || (now.picture >= gPool[0] && now.picture < gPool[0] + gPool[1]), "reads %08x", w[5]);
	CHECK(w[5] >> 30 == 3, "address %08x", w[5]);
	now.number = numberOf(pixelsAt(now.picture), kPitch / 4, kWide, kHigh);
	w += 8;
	if (!(w[0] & kEnd)) {
		CHECK((w[0] & 0xff000000) == (kValid | 8 << 24) && w[2] == kPremultiplied, "pointer %08x %08x", w[0], w[2]);
		now.x = (w[1] & 0xffff) - (gPlace & 0xffff);
		now.y = (w[1] >> 16) - (gPlace >> 16);
		now.pointer = numberOf(pixelsAt(w[5] & 0x3fffffff), (w[7] & 0xffff) / 4, w[3] & 0xffff, w[3] >> 16);
		w += 8;
	}
	CHECK(w[0] == kEnd, "no end: %08x", w[0]);
	return now;
}

static uint32_t gNewest;                        // the newest picture that was on the screen

// The display's next frame: the one before was whole until its end; then the new list counts.
void
vsync()
{
	static bool begun;
	if (begun) {
		const Shown now = scan();
		CHECK(!memcmp(&now, &gShown, sizeof(now)), "changed while on the screen: %u to %u, pointer %u to %u", gShown.number, now.number,
		    gShown.pointer, now.pointer);
	}
	begun = true;
	uint32_t *active = gRegisters + (kActive + 4 * gChannel) / 4;
	*active = gRegisters[(kHead + 4 * gChannel) / 4];
	uint32_t *w = gRegisters + kList / 4 + *active;
	w[4] = gRandom();                               // the hardware writes there
	w[6] = gRandom();
	gShown = scan();
	CHECK(gShown.number >= gNewest, "picture %u after %u", gShown.number, gNewest);
	gNewest = gShown.number;
	gFrames++;
	gTime += 16667;
}

struct Drawing {
	uint64_t job;
	uint32_t *to, number;
	bool good, begun;
	int place;                              // one of WindowServer's own buffers; -1: none
};
static std::deque<Drawing> gQueue;
static uint64_t gSubmitted, gCompleted;
static bool gWaits = true;                      // false: to see that the test notices

static void
fill(uint32_t *to, uint32_t number, uint32_t from, uint32_t end)
{
	for (uint32_t y = from; y < end; y++) {
		std::fill_n(to + y * kPitch / 4, kWide, 0xff000000 | number);
	}
}

// The GPU gets half a job further.
static void
draw()
{
	if (gQueue.empty()) {
		return;
	}
	Drawing &d = gQueue.front();
	if (!d.begun) {
		if (d.place >= 0 && gWaits) {
			PIEScanoutWait(d.place);        // as the driver's thread does it
		}
		fill(d.to, d.number, 0, kHigh / 2);
		d.begun = true;
		return;
	}
	if (d.good) {
		fill(d.to, d.number, kHigh / 2, kHigh);
	}
	PIEScanoutJobDone(d.job, d.good);
	gCompleted = d.job;
	gQueue.pop_front();
}

static void
sometime()              // other things go on meanwhile
{
	while (chance(50)) {
		chance(60) ? draw() : vsync();
	}
}

static void
run(unsigned seed, int mode)
{
	gRandom.seed(seed);
	for (unsigned frame = 0; frame < 400; frame++) {
		const uint32_t surface = 1 + gRandom() % 3, picture = ++gNumber;
		bool direct = false, good = true;
		if (chance(30)) {                       // the pointer moves, or looks different
			static uint32_t pixels[40 * 40], shape = 1;
			const uint32_t side = 8 + gRandom() % 32, x = gRandom() % (kWide - side), y = gRandom() % 4;
			const bool looks = chance(40) || s.pointer < 0 || s.w != int(side);
			if (looks) {
				std::fill_n(pixels, side * side, 0xff000000 | ++shape);
			}
			if (chance(10)) {
				PIEScanoutPointer(nullptr, 0, 0, 0, 0);
				CHECK(s.pointer < 0, "pointer %d", s.pointer);
			} else {
				PIEScanoutPointer(looks ? pixels : nullptr, int(x), int(y), int(side), int(side));
				CHECK(s.x == int(x) && s.y == int(y) && s.pointer >= 0, "pointer at %d,%d", s.x, s.y);
			}
			gPointers++;
			sometime();
		}
		// The driver draws the picture where the display reads it.
		const uint64_t job = PIEScanoutPending();
		const bool waits = job && !chance(10);  // the driver does not wait for ever
		if (waits) {
			while (gCompleted < job) {
				draw();
			}
			CHECK(!PIEScanoutPending(), "still waits for job %llu", (unsigned long long)job);
		}
		unsigned index = 99;
		bool lost = false, early = false;
		uint32_t w, h, p;
		CHECK(PIEScanoutSize(w, h, p) == (mode == 1) && w == kWide && h == kHigh && p == kPitch, "size");
		const bool tries = !chance(4);          // or it copies for reasons of its own
		const bool held = job && !waits && gTime - s.since < kHoldUs;
		const IOReturn ret = tries ? PIEScanoutTake(surface, kWide, kHigh, kPitch, index, lost) : kIOReturnUnsupported;
		CHECK(mode == 1 || ret == kIOReturnUnsupported, "%x", ret);
		CHECK(!tries || !held || ret == kIOReturnBusy, "a picture that was asked for is thrown away: %x", ret);
		if (ret == kIOReturnSuccess) {
			direct = true;
			CHECK(index < kScreens, "number %u", index);
			sometime();
			if (chance(5)) {                // the driver could not draw it
				CHECK(PIEScanoutGive(surface, index, false, 0, true), "not given up");
				direct = false;
			} else {
				early = chance(15);
				if (early) {            // WindowServer asks before the driver has said that it is drawn
					CHECK(PIEScanoutSwap(surface), "refused");
					sometime();
				}
				good = early || !chance(4);
				gQueue.push_back({++gSubmitted, pixelsAt(PIEScanoutMemory(index)->at), picture, good, false, -1});
				sometime();
				// As PIEV3DUserClient::direct() does it: that a job has failed is known if it is over already.
				const bool over = gCompleted >= gSubmitted;
				CHECK(PIEScanoutGive(surface, index, good || !over, gSubmitted, over), "refused");
				gPictures++;
				gFailed += !good;
			}
			sometime();
		}
		if (chance(5) && !early) {
			continue;                       // this picture is never asked for
		}
		if (!early && !(direct && PIEScanoutSwap(surface))) {
			// The other way: the display's driver copies it.
			PIEScanoutForget(surface);
			CHECK(!PIEScanoutSwap(surface), "an old picture is taken for the new one");
			while (!gQueue.empty()) {
				draw();
			}
			// The firmware's framebuffer may be seen just now: copying into it is allowed to be seen half done.
			gShown = {};
			fill(pixelsAt(kFramebuffer), picture, 0, kHigh);
			PIEScanoutFirmware();
			gShown = scan();
			gStages++;
			CHECK(s.screen < 0, "screen %d", s.screen);
		} else if (good) {
			// It is there when the GPU is done and the next frame has begun, whatever else happens.
			while (chance(30)) {
				CHECK(PIEScanoutSwap(surface), "asked again: refused");
				sometime();
			}
			if (chance(30)) {
				while (gCompleted < gSubmitted) {
					draw();
				}
				vsync();
				CHECK(gShown.number == picture, "on the screen: %u, asked for: %u", gShown.number, picture);
			}
		}
		sometime();
		gTime += gRandom() % 20000;
	}
	while (!gQueue.empty()) {
		draw();
	}
	vsync();
}

// WindowServer draws into full-screen buffers that the display reads as they are, and shows one after the other.
static void
runOwn(unsigned seed, bool mixed)
{
	gRandom.seed(seed);
	const unsigned count = 2 + seed % 3;
	int place[4], last = -1, seen = -1;     // asked for last; the last one that came out well
	uint32_t w, h, p;
	CHECK(PIEScanoutSize(w, h, p), "size");
	for (unsigned i = 0; i < count; i++) {
		IOMemoryDescriptor *m = nullptr;
		CHECK(PIEScanoutOwn(kWide, kHigh + 1, kPitch, kBytes, &m) < 0 && PIEScanoutOwn(kWide, kHigh, kPitch + 64, kBytes, &m) < 0 &&
		    PIEScanoutOwn(kWide, kHigh, kPitch, (1 << 20) + 1, &m) < 0 && !m, "another size, and it says yes");
		while ((place[i] = PIEScanoutOwn(kWide, kHigh, kPitch, kBytes, &m)) < 0) {
			vsync();                        // those of the run before may still be on the screen
			CHECK(seed, "no room");
		}
		CHECK(place[i] >= int(kScreens) && m && PIEScanoutBytes(place[i]) == reinterpret_cast<uint8_t *>(pixelsAt(m->at)), "place %d", place[i]);
		for (unsigned k = 0; k < i; k++) {
			CHECK(place[k] != place[i], "given twice: %d", place[i]);
		}
	}
	for (unsigned frame = 0; frame < 300; frame++) {
		const uint32_t number = ++gNumber;
		unsigned i = gRandom() % count;
		while (place[i] == last || place[i] == seen) {  // never the one it has shown last
			i = (i + 1) % count;
		}
		const uint32_t surface = 100 + i, picture = number;
		const bool good = count < 3 || last != seen || !chance(3);      // with two there is no third to go on with
		const unsigned jobs = 1 + gRandom() % 2;        // what is under it first
		while (gSubmitted - gCompleted > kPIEJobs - jobs) {
			draw();                         // the queue is full
		}
		for (unsigned k = 0; k < jobs; k++) {
			gQueue.push_back({++gSubmitted, pixelsAt(placeAt(unsigned(place[i]))), picture, good, false, place[i]});
			sometime();
		}
		if (mixed && chance(10)) {              // the other way once in a while: there are other layers
			while (!gQueue.empty()) {
				draw();
			}
			gShown = {};
			fill(pixelsAt(kFramebuffer), picture, 0, kHigh);
			PIEScanoutLeave();
			PIEScanoutFirmware();
			gShown = scan();
			last = seen = -1;
			continue;
		}
		CHECK(PIEScanoutShow(place[i], surface, gCompleted < gSubmitted ? gSubmitted : 0), "refused");
		last = place[i];
		seen = good ? last : seen;
		gOwn++;
		gFailed += !good;
		sometime();
		if (good && chance(30)) {
			while (!gQueue.empty()) {
				draw();
			}
			vsync();
			CHECK(gShown.number == picture, "on the screen: %u, asked for: %u", gShown.number, picture);
		}
		gTime += gRandom() % 20000;
	}
	while (!gQueue.empty()) {
		draw();
	}
	vsync();
	const uint32_t shown = gShown.number;
	gShown = {};
	fill(pixelsAt(kFramebuffer), shown, 0, kHigh);
	gShown = scan();
	for (unsigned i = 0; i < count; i++) {
		PIEScanoutReturn(place[i]);
	}
	IOMemoryDescriptor *m = nullptr;
	const int again = PIEScanoutOwn(kWide, kHigh, kPitch, kBytes, &m);      // not the one that is still to be seen
	CHECK(again != s.screen && again >= 0, "%d is given away, and the display reads %d", again, s.screen);
	PIEScanoutReturn(again);
	PIEScanoutFirmware();
	vsync();
	CHECK(gShown.number == shown, "after the end: %u, before: %u", gShown.number, shown);
}

int
main(int argc, char **)
{
	gWaits = argc < 2;
	const uint32_t firmware[] = {kValid | 8u << 24 | 2 << 13 | kUnity | kRGBA8888, 0, 1u << 30 | 0xfff0, kHigh << 16 | kWide, 0, 0xc0000000 | kFramebuffer,
	    0, kPitch, kEnd};
	PIEScanoutInit(kWide, kHigh, kPitch, kFramebuffer, pixelsAt(kFramebuffer));
	CHECK(!PIEScanoutSwitch(1), "no output is on, and it says yes");
	gChannel = 1;
	gRegisters[(kControl + kChannelStride) / 4] = kEnabled;
	gRegisters[(kHead + 4) / 4] = gRegisters[(kActive + 4) / 4] = kFirmwareList;
	memcpy(gRegisters + kList / 4 + kFirmwareList, firmware, sizeof(firmware));
	gRegisters[kList / 4 + kFirmwareList + 3]++;    // another size
	CHECK(!PIEScanoutSwitch(1), "a layer that is not the framebuffer, and it says yes");
	gRegisters[kList / 4 + kFirmwareList + 3]--;
	for (uint32_t i = 0; i < kLists * kWords; i++) {
		gRegisters[kList / 4 + kOurs + i] = gRandom();
	}
	static uint32_t before[0x8000 / 4];
	memcpy(before, gRegisters, sizeof(before));
	vsync();
	for (unsigned seed = 0; seed < 300; seed++) {
		const int mode = seed % 10 == 9 ? 2 : 1;
		CHECK(PIEScanoutSwitch(mode) && PIEScanoutMode() == mode, "mode %d", mode);
		if (mode == 1 && seed % 3 == 0) {
			runOwn(seed, seed % 2);
		}
		run(seed, mode);
		uint32_t row[kWide];
		CHECK(PIEScreenRow(kHigh - 1, row) && (row[kWide - 1] & 0xffffff) == gShown.number, "screenshot: %08x", row[kWide - 1]);
		if (seed % 7 == 0) {                    // dark, and back
			const uint32_t number = gShown.number;
			gShown = {};
			fill(pixelsAt(kFramebuffer), number, 0, kHigh);
			gShown = scan();
			PIEScanoutBlank(true);
			vsync();
			CHECK(gShown.picture == kFramebuffer && !gShown.pointer, "not dark: %08x", gShown.picture);
			PIEScanoutBlank(false);
			vsync();
			CHECK(gShown.number == number, "after the dark: %u, before: %u", gShown.number, number);
		}
		if (seed % 7 == 1) {                    // the firmware shows its own list; the next change is ours again
			const uint32_t number = gShown.number;
			fill(pixelsAt(kFramebuffer), number, 0, kHigh);
			gRegisters[(kHead + 4) / 4] = kFirmwareList;
			vsync();
			vsync();
			CHECK(gShown.picture == kFramebuffer, "not the firmware's: %08x", gShown.picture);
			unsigned index;
			bool lost;
			gTime += 2 * kHoldUs;                   // whatever was on its way is given up
			if (mode == 1) {
				CHECK(PIEScanoutTake(9, kWide, kHigh, kPitch, index, lost) == kIOReturnSuccess, "take");
				CHECK(int(index) != s.screen, "the picture that comes back is given away");
				PIEScanoutGive(9, index, false, 0, true);
			}
			PIEScanoutBlank(true);
			PIEScanoutBlank(false);
			vsync();
			CHECK(gShown.number == number, "after the firmware: %u, before: %u", gShown.number, number);
		}
		if (seed % 5 == 0) {                    // off, as after sysctl kern.macflip=0
			fill(pixelsAt(kFramebuffer), gShown.number, 0, kHigh);
			PIEScanoutSwitch(0);
			vsync();
			CHECK(gRegisters[(kActive + 4) / 4] == kFirmwareList && gShown.picture == kFramebuffer, "the firmware's list is not back");
			for (uint32_t i = kOurs; i < kOurs + kLists * kWords; i++) {
				CHECK(gRegisters[kList / 4 + i] == before[kList / 4 + i], "word %u was not put back", i);
			}
			uint32_t w;
			CHECK(!PIEScreenRow(0, &w) && !PIEScanoutPending() && !PIEScanoutSwap(1), "off, and still at work");
		}
		CHECK(!gLocked, "still locked");
	}
	macflipInfo(new sysctl_req{});
	printf("PASS: %u frames, %u pictures without a copy (%u failed jobs), %u copied, %u changes of the pointer, %u of WindowServer's own buffers; late %llu, dropped %llu\n", gFrames,
	    gPictures, gFailed, gStages, gPointers, gOwn, (unsigned long long)s.late, (unsigned long long)s.dropped);
}
