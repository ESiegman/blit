// A Clang plugin with a pass of its own (make.sh): StampTheReturns, run last,
// flips bits of each integer a function returns.
#include "llvm/IR/IRBuilder.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
using namespace llvm;

struct StampTheReturns : PassInfoMixin<StampTheReturns> {
    PreservedAnalyses run(Function& f, FunctionAnalysisManager&) {
        bool any = false;
        for (BasicBlock& b : f) {
            auto* r = dyn_cast<ReturnInst>(b.getTerminator());
            Value* const v = r ? r->getReturnValue() : nullptr;
            if (!v || !v->getType()->isIntegerTy()) continue;
            r->setOperand(0, BinaryOperator::CreateXor(v, ConstantInt::get(v->getType(), 42), "stamped", r->getIterator()));
            any = true;
        }
        return any ? PreservedAnalyses::none() : PreservedAnalyses::all();
    }
};

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
    return {LLVM_PLUGIN_API_VERSION, "stamp", "1", [](PassBuilder& b) {
        b.registerOptimizerLastEPCallback([](ModulePassManager& m, auto&&...) { m.addPass(createModuleToFunctionPassAdaptor(StampTheReturns())); });
    }};
}
