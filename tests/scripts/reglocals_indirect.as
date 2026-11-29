// SPDX-License-Identifier: BSD-2-Clause

int changingValue = 10;

interface LocalOperation
{
    int apply(int lhs, double rhs);
}

class LocalImplementation : LocalOperation
{
    int apply(int lhs, double rhs)
    {
        changingValue += 5;
        return 2 * lhs + int(rhs);
    }
}

funcdef int LocalFunction(int, double);

int addValues(int lhs, double rhs)
{
    return lhs + int(rhs);
}

int divideValues(int lhs, double rhs)
{
    return int(rhs) / (lhs - 11);
}

void callInterface(LocalOperation@ op)
{
    int snapshot = changingValue;
    int count = snapshot + 2;
    double left = 2.5, right = 4.0;
    count += 3;
    left += 0.5;

    try { count += op.apply(count, left); }
    catch { print("caught interface"); }

    right += left;
    snapshot += 1;
    print(int64(count));
    print(int64(right * 2));
    print(int64(snapshot));
    print(int64(changingValue));
}

void callHandle(LocalFunction@ op)
{
    int left = 4, right = 7;
    double low = 1.5, high = 2.5;
    left += right;
    right -= 2;
    low += high;
    high *= 2;

    try { left += op(left, low); }
    catch { print("caught handle"); }

    right += left;
    high += low;
    print(int64(left));
    print(int64(right));
    print(int64(low * 2));
    print(int64(high * 2));
}

void testInterface() { callInterface(LocalImplementation()); }
void testHandle() { callHandle(@addValues); }

void testDelegate()
{
    LocalImplementation@ obj = LocalImplementation();
    LocalFunction@ op = LocalFunction(obj.apply);
    callHandle(op);
}

void testException() { callHandle(@divideValues); }
void testNullInterface() { callInterface(null); }
void testNullHandle() { callHandle(null); }
