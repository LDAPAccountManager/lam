<?php

declare(strict_types=1);

namespace Facile\JoseVerifier\Builder;

use Facile\JoseVerifier\JWK\JwksProviderInterface;
use Facile\JoseVerifier\TokenVerifierInterface;

/**
 * @psalm-api
 *
 * @psalm-import-type ClientMetadataType from TokenVerifierInterface
 * @psalm-import-type IssuerMetadataType from TokenVerifierInterface
 *
 * @template T of TokenVerifierInterface
 */
interface TokenVerifierBuilderInterface
{
    /**
     * @psalm-return static
     */
    public function withClockTolerance(int $clockTolerance): TokenVerifierBuilderInterface;

    /**
     * @psalm-return static
     */
    public function withAadIssValidation(bool $aadIssValidation): TokenVerifierBuilderInterface;

    /**
     * @psalm-return static
     */
    public function withJwksProvider(JwksProviderInterface $jwksProvider): TokenVerifierBuilderInterface;

    /**
     * @psalm-return static
     */
    public function withClientJwksProvider(JwksProviderInterface $clientJwksProvider): TokenVerifierBuilderInterface;

    /**
     * @psalm-return T
     */
    public function build(): TokenVerifierInterface;
}
