<?php

declare(strict_types=1);

namespace Facile\JoseVerifier\Internal;

use Facile\JoseVerifier\Exception\InvalidTokenClaimException;
use Facile\JoseVerifier\Exception\InvalidTokenException;
use Jose\Component\Checker;
use Jose\Component\Core\AlgorithmManager;
use Jose\Component\Core\Exception\UnsupportedAlgorithmException;
use Jose\Component\Core\JWKSet;
use Jose\Component\Core\Util\JsonConverter;
use Jose\Component\Signature\Algorithm;
use Jose\Component\Signature\JWSTokenSupport;
use Jose\Component\Signature\JWSVerifier;
use Jose\Component\Signature\Serializer\CompactSerializer;
use JsonException;
use Throwable;

/**
 * @internal
 *
 * @psalm-api
 */
final class Validate
{
    private JWKSet $jwkset;

    /** @var Checker\HeaderChecker[] */
    private array $headerCheckers = [];

    /** @var Checker\ClaimChecker[] */
    private array $claimCheckers = [];

    /** @var \Jose\Component\Core\Algorithm[] */
    private array $algorithms = [];

    /** @var string[] */
    private array $mandatoryClaims = [];

    private bool $unsecuredAllowed = false;

    private function __construct(
        private string $token,
    ) {
        $this->jwkset = new JWKSet([]);

        foreach ($this->getAlgorithmMap() as $algorithmClass) {
            if (class_exists($algorithmClass)) {
                try {
                    $this->algorithms[] = new $algorithmClass();
                } catch (Throwable) {
                    // does nothing
                }
            }
        }
    }

    public static function withToken(string $token): static
    {
        return new self($token);
    }

    /**
     * @throws InvalidTokenClaimException When a JWT claim is not valid
     * @throws InvalidTokenException When the JWT is not valid
     *
     * @return array<string, mixed>
     */
    public function run(): array
    {
        $jws = (new CompactSerializer())->unserialize($this->token);
        $headerChecker = new Checker\HeaderCheckerManager($this->headerCheckers, [new JWSTokenSupport()]);
        $headerChecker->check($jws, 0);

        $signature = $jws->getSignature(0);
        $isUnsecured = 'none' === ($signature->getProtectedHeader()['alg'] ?? null);

        if ($isUnsecured) {
            if (! $this->unsecuredAllowed || '' !== $signature->getSignature()) {
                throw new InvalidTokenException('Invalid token signature');
            }
        } else {
            $verifier = new JWSVerifier(new AlgorithmManager($this->algorithms));
            try {
                $verified = $verifier->verify($jws, $this->jwkset, 0)->isVerified();
            } catch (UnsupportedAlgorithmException $e) {
                throw new InvalidTokenException($e->getMessage(), 0, $e);
            }

            if (! $verified) {
                throw new InvalidTokenException('Invalid token signature');
            }
        }

        try {
            /** @var array<string, mixed> $claims */
            $claims = JsonConverter::decode($jws->getPayload() ?? '{}');
        } catch (JsonException $e) {
            throw new InvalidTokenException('Unable to decode JWT payload', $e->getCode(), $e);
        }

        $claimChecker = new Checker\ClaimCheckerManager($this->claimCheckers);
        try {
            $claimChecker->check($claims, $this->mandatoryClaims);
        } catch (Checker\InvalidHeaderException $e) {
            throw new InvalidTokenException($e->getMessage(), 0, $e);
        } catch (Checker\InvalidClaimException $e) {
            throw new InvalidTokenClaimException($e->getMessage(), $e->getClaim(), $e->getValue(), $e);
        } catch (Checker\MissingMandatoryHeaderParameterException|Checker\MissingMandatoryClaimException $e) {
            throw new InvalidTokenException($e->getMessage(), 0, $e);
        } catch (Throwable $e) {
            throw new InvalidTokenException('An error occurred validating JWT', 0, $e);
        }

        return $claims;
    }

    /**
     * @return string[]
     *
     * @psalm-return list<class-string<Algorithm\SignatureAlgorithm|Algorithm\MacAlgorithm>>
     *
     * @psalm-suppress DeprecatedClass "EdDSA" is still needed to verify tokens that use this legacy alg
     */
    private function getAlgorithmMap(): array
    {
        return [
            Algorithm\HS256::class,
            Algorithm\HS384::class,
            Algorithm\HS512::class,
            Algorithm\RS256::class,
            Algorithm\RS384::class,
            Algorithm\RS512::class,
            Algorithm\PS256::class,
            Algorithm\PS384::class,
            Algorithm\PS512::class,
            Algorithm\ES256::class,
            Algorithm\ES384::class,
            Algorithm\ES512::class,
            Algorithm\Ed25519::class,
            Algorithm\Ed448::class,
            Algorithm\EdDSA::class,
        ];
    }

    /**
     * @param string[] $mandatoryClaims
     */
    public function withMandatory(array $mandatoryClaims): static
    {
        $clone = clone $this;
        $clone->mandatoryClaims = $mandatoryClaims;

        return $clone;
    }

    public function withClaim(Checker\ClaimChecker $checker): static
    {
        $clone = clone $this;

        $clone->claimCheckers[] = $checker;

        return $clone;
    }

    public function withHeader(Checker\HeaderChecker $checker): static
    {
        $clone = clone $this;

        $clone->headerCheckers[] = $checker;

        return $clone;
    }

    public function withJWKSet(JWKSet $jwkset): static
    {
        $clone = clone $this;
        $clone->jwkset = $jwkset;

        return $clone;
    }

    public function withUnsecuredAllowed(): static
    {
        $clone = clone $this;
        $clone->unsecuredAllowed = true;

        return $clone;
    }
}
