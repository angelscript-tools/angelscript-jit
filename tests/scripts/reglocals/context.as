// SPDX-License-Identifier: BSD-2-Clause

funcdef int LocalFunction(int, double);

int editTarget(int lhs, double rhs)
{
    editCallerLocal();
    return lhs + int(rhs);
}

int suspendTarget(int lhs, double rhs)
{
    suspendExecution();
    return lhs + int(rhs);
}

void callWithLocals(LocalFunction@ op)
{
    int preserved = 5, total = 6;
    double left = 1.25, right = 4.0;
    preserved += total;
    left *= 2;

    total += op(preserved, left);

    preserved += total;
    right += left;
    print(int64(preserved));
    print(int64(right * 2));
}

void testEdit() { callWithLocals(@editTarget); }
void testSuspend() { callWithLocals(@suspendTarget); }
