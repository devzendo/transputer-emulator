//------------------------------------------------------------------------------
//
// File        : ringbuffer.h
// Description : Ring buffer using preallocated memory.
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 24/10/2023
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#ifndef RINGBUFFER_H
#define RINGBUFFER_H

#include <cstdlib>

#include "log.h"

template <typename T>
class RingBuffer {
public:
	RingBuffer(T* myBuffer, std::size_t myBufferSize, T mySentinel) {
		buffer = myBuffer;
		sentinel = mySentinel;
		bufferSize = myBufferSize;
		if (bufferSize == 0) {
			logError("Ring buffer of size zero declared");
		}
		clear();
	}

	~RingBuffer() = default;

	// Returns next item, or the sentinel if exhausted or empty.
	T pop() {
		if (contentsSize == 0) {
			return sentinel;
		}
		T front = buffer[headIndex];
		headIndex++;
		contentsSize--;
		if (headIndex == bufferSize) {
			headIndex = 0;
		}
		return front;
	}

	// Is the buffer empty? (pop would return the sentinel in this case,
	// but you might want to store binary data, which might include the sentinel, so best to have
	// an explicit check.)
	bool empty() const {
		return contentsSize == 0;
	}

	// Is the buffer full?
	bool wrapping() const {
		return contentsSize == bufferSize;
	}

	// Append an item to the buffer, wrapping around if needed.
	void push(T newItem) {
		if (bufferSize == 0) {
			return;
		}
		tailIndex++;
		contentsSize++;
		if (tailIndex == bufferSize) {
			tailIndex = 0;
		}
		if (contentsSize > bufferSize) {
			headIndex++;
			contentsSize--;
			if (headIndex == bufferSize) {
				headIndex = 0;
			}
		}
		buffer[tailIndex] = newItem;
	}

	// Empties the ringbuffer; resets it to initial conditions.
	void clear() {
		headIndex = 1;
		tailIndex = contentsSize = 0;
	}

protected:
	T* buffer;
	T sentinel;
	std::size_t headIndex{}, tailIndex{};
	std::size_t contentsSize{}, bufferSize;
};

#endif // RINGBUFFER_H

