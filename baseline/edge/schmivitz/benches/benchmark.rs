mod example;

use criterion::{Criterion, criterion_group, criterion_main};

use merlin::Transcript;
use rand::thread_rng;
use schmivitz::{
    Proof,
    circuit::load_circuit_from_strings_prover,
    circuit_validator::validate_circuit,
    vole::functionality::{VoleProver, VoleVerifier},
};
use std::hint::black_box;

use crate::example::ExampleCircuit;

fn transcript() -> Transcript {
    Transcript::new(b"basic happy test transcript")
}

fn benchmark_aes256(c: &mut Criterion) {
    let mini_circuit_bytes = include_str!("../circuits/aes_256_conv.sieve");
    let private_input_bytes = include_str!("../circuits/aes_256_conv_private.sieve");

    c.bench_function("aes256_parse", |b| {
        b.iter(|| {
            let circuit = load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes);
            std::hint::black_box(circuit.is_ok());
        })
    });

    let circuit =
        load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes).unwrap();
    validate_circuit(&circuit).unwrap();

    c.bench_function("aes256_prove_interp", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                &circuit,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    let rng = &mut thread_rng();
    let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
        &circuit,
        &mut transcript(),
        rng,
    )
    .unwrap();

    c.bench_function("aes256_verify_interp", |b| {
        b.iter(|| {
            let verif = proof.verify_with_circuit(&circuit, &mut transcript());
            assert!(verif.is_ok());
            std::hint::black_box(verif.is_ok())
        })
    });

}

fn benchmark_example_10000(c: &mut Criterion) {
    let mini_circuit_bytes = include_str!("../circuits/example_10000.sieve");
    let private_input_bytes = include_str!("../circuits/example_10000_private.sieve");

    c.bench_function("example_parse", |b| {
        b.iter(|| {
            let circuit = load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes);
            black_box(circuit.is_ok());
        })
    });

    let circuit =
        load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes).unwrap();

    c.bench_function("example_prove_interp", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                &circuit,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    let rng = &mut thread_rng();
    let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
        &circuit,
        &mut transcript(),
        rng,
    )
    .unwrap();

    c.bench_function("example_verify_interp", |b| {
        b.iter(|| {
            let verif = proof.verify_with_circuit(&circuit, &mut transcript());
            assert!(verif.is_ok());
            black_box(verif.is_ok())
        })
    });

    c.bench_function("example_prove", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove(
                ExampleCircuit::<10000>,
                &circuit.private_inputs,
                circuit.max_wire_id,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    c.bench_function("example_verify", |b| {
        b.iter(|| {
            let verif = proof.verify(ExampleCircuit::<10000>, &mut transcript());
            assert!(verif.is_ok());
            black_box(verif.is_ok())
        })
    });
}

fn benchmark_example_100000(c: &mut Criterion) {
    let mini_circuit_bytes = include_str!("../circuits/example_100000.sieve");
    let private_input_bytes = include_str!("../circuits/example_10000_private.sieve");

    c.bench_function("example_100000_parse", |b| {
        b.iter(|| {
            let circuit = load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes);
            black_box(circuit.is_ok());
        })
    });

    let circuit =
        load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes).unwrap();

    c.bench_function("example_100000_prove_interp", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                &circuit,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    let rng = &mut thread_rng();
    let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
        &circuit,
        &mut transcript(),
        rng,
    )
    .unwrap();

    c.bench_function("example_100000_verify_interp", |b| {
        b.iter(|| {
            let verif = proof.verify_with_circuit(&circuit, &mut transcript());
            assert!(verif.is_ok());
            black_box(verif.is_ok())
        })
    });

    c.bench_function("example_100000_prove", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove(
                ExampleCircuit::<100000>,
                &circuit.private_inputs,
                circuit.max_wire_id,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    let proof = Proof::<VoleProver, VoleVerifier>::prove(
        ExampleCircuit::<100000>,
        &circuit.private_inputs,
        circuit.max_wire_id,
        &mut transcript(),
        rng,
    )
    .unwrap();

    c.bench_function("example_100000_verify", |b| {
        b.iter(|| {
            let verif = proof.verify(ExampleCircuit::<100000>, &mut transcript());
            assert!(verif.is_ok());
            black_box(verif.is_ok())
        })
    });
}

fn benchmark_sha256(c: &mut Criterion) {
    let mini_circuit_bytes = include_str!("../circuits/sha256_conv.sieve");
    let private_input_bytes = include_str!("../circuits/sha256_conv_private.sieve");

    c.bench_function("sha256_parse", |b| {
        b.iter(|| {
            let circuit = load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes);
            std::hint::black_box(circuit.is_ok());
        })
    });

    let circuit =
        load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes).unwrap();
    validate_circuit(&circuit).unwrap();

    c.bench_function("sha256_prove", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                &circuit,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    let rng = &mut thread_rng();
    let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
        &circuit,
        &mut transcript(),
        rng,
    )
    .unwrap();

    c.bench_function("sha256_verify", |b| {
        b.iter(|| {
            let verif = proof.verify_with_circuit(&circuit, &mut transcript());
            assert!(verif.is_ok());
            std::hint::black_box(verif.is_ok())
        })
    });
}

fn benchmark_sha3(c: &mut Criterion) {
    let mini_circuit_bytes = include_str!("../circuits/sha3_conv.sieve");
    let private_input_bytes = include_str!("../circuits/sha3_conv_private.sieve");

    c.bench_function("sha3_parse", |b| {
        b.iter(|| {
            let circuit = load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes);
            std::hint::black_box(circuit.is_ok());
        })
    });

    let circuit =
        load_circuit_from_strings_prover(mini_circuit_bytes, private_input_bytes).unwrap();
    validate_circuit(&circuit).unwrap();

    c.bench_function("sha3_prove", |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                &circuit,
                &mut transcript(),
                rng,
            )
            .unwrap();
            black_box(proof)
        })
    });

    let rng = &mut thread_rng();
    let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
        &circuit,
        &mut transcript(),
        rng,
    )
    .unwrap();

    c.bench_function("sha3_verify", |b| {
        b.iter(|| {
            let verif = proof.verify_with_circuit(&circuit, &mut transcript());
            assert!(verif.is_ok());
            std::hint::black_box(verif.is_ok())
        })
    });
}

fn benchmark_synth(c: &mut Criterion) {
    for (name, cb, pb) in [
        ("merkle2",    include_str!("../circuits/merkle2.sieve"),    include_str!("../circuits/merkle2_conv_private.sieve")),
        ("merkle5",    include_str!("../circuits/merkle5.sieve"),    include_str!("../circuits/merkle5_conv_private.sieve")),
        ("flatland",   include_str!("../circuits/flatland.sieve"),   include_str!("../circuits/flatland_conv_private.sieve")),
        ("spillhell",  include_str!("../circuits/spillhell.sieve"),  include_str!("../circuits/spillhell_conv_private.sieve")),
        ("spillstorm", include_str!("../circuits/spillstorm.sieve"), include_str!("../circuits/spillstorm_conv_private.sieve")),
        ("bigflat",    include_str!("../circuits/bigflat.sieve"),    include_str!("../circuits/bigflat_conv_private.sieve")),
    ] {
        let circuit = load_circuit_from_strings_prover(cb, pb).unwrap();
        validate_circuit(&circuit).unwrap();
        c.bench_function(&format!("{name}_prove"), |b| {
            b.iter(|| {
                let rng = &mut thread_rng();
                let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                    &circuit, &mut transcript(), rng).unwrap();
                black_box(proof)
            })
        });
        let rng = &mut thread_rng();
        let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
            &circuit, &mut transcript(), rng).unwrap();
        c.bench_function(&format!("{name}_verify"), |b| {
            b.iter(|| {
                let v = proof.verify_with_circuit(&circuit, &mut transcript());
                assert!(v.is_ok());
                std::hint::black_box(v.is_ok())
            })
        });
    }
}


fn benchmark_file(c: &mut Criterion) {
    let base = match std::env::var("MK_BASE") { Ok(b) => b, Err(_) => return };
    let name = std::env::var("MK_NAME").unwrap_or_else(|_| base.rsplit('/').next().unwrap().to_string());
    let cb: &'static str = Box::leak(std::fs::read_to_string(format!("{base}.sieve")).unwrap().into_boxed_str());
    let pb: &'static str = Box::leak(std::fs::read_to_string(format!("{base}_conv_private.sieve")).unwrap().into_boxed_str());
    let circuit = load_circuit_from_strings_prover(cb, pb).unwrap();
    validate_circuit(&circuit).unwrap();
    c.bench_function(&format!("{name}_prove"), |b| {
        b.iter(|| {
            let rng = &mut thread_rng();
            let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
                &circuit, &mut transcript(), rng).unwrap();
            black_box(proof)
        })
    });
    let rng = &mut thread_rng();
    let proof = Proof::<VoleProver, VoleVerifier>::prove_with_circuit::<_>(
        &circuit, &mut transcript(), rng).unwrap();
    c.bench_function(&format!("{name}_verify"), |b| {
        b.iter(|| {
            let v = proof.verify_with_circuit(&circuit, &mut transcript());
            assert!(v.is_ok());
            std::hint::black_box(v.is_ok())
        })
    });
}

criterion_group!(
    benches,
    benchmark_aes256,
    benchmark_sha256,
    benchmark_sha3,
    benchmark_example_10000,
    benchmark_example_100000,
    benchmark_synth,
    benchmark_file
);
criterion_main!(benches);
