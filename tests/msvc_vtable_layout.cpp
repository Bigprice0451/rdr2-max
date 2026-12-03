// Compiled by tests/run_tests.sh with clang in MSVC ABI mode
// (-triple x86_64-pc-windows-msvc -fdump-vtable-layouts) to confirm the slot
// of Get(const char*, unsigned int*) and Set(const char*, unsigned int) that
// src/ngx_params.hpp relies on.
// The declaration order is copied from NVIDIA's nvsdk_ngx_params.h.
struct ID3D11Resource;
struct ID3D12Resource;
typedef int NVSDK_NGX_Result;

struct NVSDK_NGX_Parameter
{
	virtual void Set(const char *InName, unsigned long long InValue) = 0;
	virtual void Set(const char *InName, float InValue) = 0;
	virtual void Set(const char *InName, double InValue) = 0;
	virtual void Set(const char *InName, unsigned int InValue) = 0;
	virtual void Set(const char *InName, int InValue) = 0;
	virtual void Set(const char *InName, ID3D11Resource *InValue) = 0;
	virtual void Set(const char *InName, ID3D12Resource *InValue) = 0;
	virtual void Set(const char *InName, void *InValue) = 0;

	virtual NVSDK_NGX_Result Get(const char *InName, unsigned long long *OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, float *OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, double *OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, unsigned int *OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, int *OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, ID3D11Resource **OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, ID3D12Resource **OutValue) const = 0;
	virtual NVSDK_NGX_Result Get(const char *InName, void **OutValue) const = 0;

	virtual void Reset() = 0;
};

struct Impl : NVSDK_NGX_Parameter
{
	void Set(const char *, unsigned long long) override {}
	void Set(const char *, float) override {}
	void Set(const char *, double) override {}
	void Set(const char *, unsigned int) override {}
	void Set(const char *, int) override {}
	void Set(const char *, ID3D11Resource *) override {}
	void Set(const char *, ID3D12Resource *) override {}
	void Set(const char *, void *) override {}
	NVSDK_NGX_Result Get(const char *, unsigned long long *) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, float *) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, double *) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, unsigned int *) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, int *) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, ID3D11Resource **) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, ID3D12Resource **) const override { return 0; }
	NVSDK_NGX_Result Get(const char *, void **) const override { return 0; }
	void Reset() override {}
};

Impl instance;
