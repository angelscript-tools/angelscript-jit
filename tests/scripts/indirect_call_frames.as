// SPDX-License-Identifier: BSD-2-Clause

interface FrameOperation
{
    int apply(int value);
}

class DoubleValue : FrameOperation
{
    int apply(int value) { return value * 2; }
}

class RecursiveOperation : FrameOperation
{
    int apply(int value)
    {
        if (value == 0) return 0;
        FrameOperation@ next = this;
        return next.apply(value - 1) + 1;
    }
}

funcdef int FrameFunction(int);

int increment(int value) { return value + 1; }

int withObjects(int value)
{
    string label = "jit";
    array<int> values(2);
    values[0] = value;
    values[1] = int(label.length());
    return values[0] + values[1];
}

int divide(int value)
{
    array<int> values(1);
    values[0] = value;
    return values[0] / (value - 7);
}

void testInterface()
{
    FrameOperation@ op = DoubleValue();
    print(int64(op.apply(7)));
}

void testFuncdefLoop()
{
    FrameFunction@ op = @increment;
    int sum = 0;
    for (int i = 0; i < 6; i++)
    {
        // Alternate between targets with different frame layouts at the same call site.
        if (i % 2 == 0) @op = @increment;
        else @op = @withObjects;
        sum += op(i);
    }
    print(int64(sum));
}

void testDelegate()
{
    DoubleValue@ target = DoubleValue();
    FrameFunction@ op = FrameFunction(target.apply);
    print(int64(op(5)));
}

void testStackGrowth()
{
    // Outgrow the initial stack block and cross the native direct-call limit.
    FrameOperation@ op = RecursiveOperation();
    print(int64(op.apply(2048)));
}

void testException()
{
    FrameFunction@ op = @divide;
    try { print(int64(op(7))); }
    catch { print("caught"); }
    @op = @withObjects;
    print(int64(op(9)));
}

int recurseDirect(int value)
{
    if (value == 0) return 0;
    return recurseDirect(value - 1) + 1;
}
